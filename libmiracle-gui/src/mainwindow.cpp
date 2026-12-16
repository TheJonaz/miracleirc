// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/mainwindow.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCalendarWidget>
#include <QClipboard>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSplitter>
#include <QSslCertificate>
#include <QSslError>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QEvent>
#include <QFileInfo>
#include <QHeaderView>
#include <QRegularExpression>
#include <QSystemTrayIcon>
#include <QIcon>
#include <QMenu>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QTimer>

#include "miracle/binary.h"
#include "miracle/casemap.h"
#include "miracle/gui/aboutdialog.h"
#include "miracle/gui/asciiplay.h"
#include "miracle/gui/autorule.h"
#include "miracle/gui/banlistdialog.h"
#include "miracle/gui/channellistdialog.h"
#include "miracle/gui/connectdialog.h"
#include "miracle/gui/dccmanager.h"
#include "miracle/gui/mediauploader.h"
#include "miracle/gui/noteswindow.h"
#include "miracle/gui/screenshot.h"
#include "miracle/gui/serverlistdialog.h"
#include "miracle/gui/settingsdialog.h"
#include "miracle/gui/updatechecker.h"
#include "miracle/net/connection.h"
#include "miracle/parser.h"
#include "miracle/version.h"

namespace miracle::gui {
namespace {

/// The key the status window is filed under. Empty, because it is the window
/// that owns everything with no target of its own.
const QString kStatusKey = QString();

/// The name to show a person. The binary is `miracle` and the package is
/// `miracleirc`, both lower case because that is what those namespaces
/// require; this is how the application asks to be *read*, spaced and
/// capitalised, wherever it speaks for itself.
const QString kDisplayName = QStringLiteral("Miracle IRC");

/// The QUIT reason the client sends when it leaves on its own — closing,
/// disconnecting from the toolbar or menu, or a bare `/quit`. It names the
/// client and its version and points at its home, the small signature an IRC
/// client leaves in the channels it departs. A `/quit <reason>` overrides it.
std::string defaultQuitMessage() {
    // The short version, without the build date: a QUIT line is read by a
    // whole channel, and the date stamp there is noise.
    return QStringLiteral("%1 %2 - https://miracle.thern.io")
        .arg(kDisplayName,
             QString::fromUtf8(kVersionShort.data(),
                               static_cast<qsizetype>(kVersionShort.size())))
        .toStdString();
}

FormattedText formatted(const QString& text) {
    return parseFormatting(text.toStdString());
}

/// Parses an IRCv3 server-time tag ("2023-08-15T12:34:56.789Z", always UTC)
/// into a local QDateTime. Invalid — meaning "stamp it now" — when the tag is
/// absent or unparseable.
QDateTime parseServerTime(const std::string& iso) {
    if (iso.empty()) {
        return {};
    }
    QDateTime dt = QDateTime::fromString(QString::fromStdString(iso), Qt::ISODateWithMs);
    if (!dt.isValid()) {
        return {};
    }
    if (dt.timeSpec() == Qt::LocalTime) {
        dt.setTimeSpec(Qt::UTC);  // the tag is defined as UTC; assume it if unmarked
    }
    return dt.toLocalTime();
}

/// The server-time of an event, for the events that carry one. A compile-time
/// check keeps this working across the whole variant: events without a `time`
/// member simply yield an invalid time.
template <class T>
QDateTime eventTimeOf(const T& event) {
    if constexpr (requires { event.time; }) {
        return parseServerTime(event.time);
    } else {
        return {};
    }
}

QString qs(const std::string& text) {
    return QString::fromStdString(text);
}

/// Case-insensitive glob match with '*' (any run) and '?' (one character), the
/// shape of an IRC ignore mask. Iterative with a backtrack point, so a pattern
/// of many stars cannot blow the stack.
bool globMatch(const QString& pattern, const QString& text) {
    int p = 0;
    int t = 0;
    int star = -1;
    int mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() &&
            (pattern[p] == QLatin1Char('?') ||
             pattern[p].toLower() == text[t].toLower())) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == QLatin1Char('*')) {
            star = p++;
            mark = t;
        } else if (star != -1) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == QLatin1Char('*')) {
        ++p;
    }
    return p == pattern.size();
}

/// Completes what a person typed to /ban, /ignore or /autoop into a full
/// nick!user@host mask. A bare word is a nick, and becomes "nick!*@*" — the
/// narrowest mask that follows the person rather than the host. A user@host
/// gets "*!" in front, and a nick!user gets "@*" behind.
///
/// The client fills the gaps itself because a server left to do it guesses
/// differently: given "*amelia@example.org", ratbox and its kin read the part
/// before the @ as a nick and set "amelia!*@example.org" (the leading star
/// trimmed as well), which is not the ban that was typed.
QString normalizeMask(const QString& raw) {
    QString mask = raw.trimmed();
    if (mask.isEmpty()) {
        return mask;
    }
    const bool hasBang = mask.contains(QLatin1Char('!'));
    const bool hasAt = mask.contains(QLatin1Char('@'));
    if (!hasBang && !hasAt) {
        return mask + QStringLiteral("!*@*");
    }
    if (!hasBang) {
        return QStringLiteral("*!") + mask;
    }
    if (!hasAt) {
        return mask + QStringLiteral("@*");
    }
    return mask;
}

/// The toolbar icon of a given name, built from the two embedded sizes.
///
/// The artwork is drawn as SVG under resources/icons, but what ships is PNG
/// rasterised from it at build authoring time: that keeps the toolbar off the
/// Qt SVG module, which is a runtime dependency the package would otherwise
/// have to pull in for four small pictures. QIcon is handed both a 24 and a
/// 48, and picks whichever the toolbar — normal or high-DPI — actually needs.
QIcon toolIcon(const QString& name) {
    QIcon icon;
    icon.addFile(QStringLiteral(":/icons/%1_24.png").arg(name));
    icon.addFile(QStringLiteral(":/icons/%1_48.png").arg(name));
    return icon;
}

/// Where the client looks for news of itself: the apt repository's own
/// Packages index — the same file apt reads — so the version it compares
/// against is exactly the one published, with nothing to keep in sync.
/// Overridable by MIRACLE_UPDATE_URL for a test or a different channel.
QUrl updateManifestUrl() {
    const QByteArray override = qgetenv("MIRACLE_UPDATE_URL");
    if (!override.isEmpty()) {
        return QUrl(QString::fromUtf8(override));
    }
    return QUrl(QStringLiteral(
        "https://cdn.thern.io/deb/dists/stable/main/binary-amd64/Packages"));
}

/// The tree row of the window in front, marked the way the window itself is:
/// a one-pixel line in the theme's selection colour. The rest of the row is
/// drawn as it always is, so the activity colours read the same inside it.
constexpr int kFrontRole = Qt::UserRole + 1;

class FrontRowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter, option, index);
        const QVariant colour = index.data(kFrontRole);
        if (!colour.isValid()) {
            return;
        }
        painter->save();
        painter->setPen(QPen(colour.value<QColor>(), 1));
        painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
        painter->restore();
    }
};

/// The initial network list: one, opened with the given identity.
std::vector<std::unique_ptr<ServerConnection>> makeInitialServers(SessionConfig config) {
    std::vector<std::unique_ptr<ServerConnection>> servers;
    servers.push_back(std::make_unique<ServerConnection>(std::move(config)));
    return servers;
}

}  // namespace

MainWindow::MainWindow(SessionConfig config, QWidget* parent)
    : QMainWindow(parent),
      servers_(makeInitialServers(std::move(config))),
      active_(servers_.front().get()),
      theme_(Theme::dark()) {
    setWindowTitle(tr("MiracleIRC"));
    resize(1100, 720);

    sessionSaveTimer_ = new QTimer(this);
    sessionSaveTimer_->setSingleShot(true);
    sessionSaveTimer_->setInterval(2000);
    connect(sessionSaveTimer_, &QTimer::timeout, this, &MainWindow::saveOpenNetworks);

    playbackTimer_ = new QTimer(this);
    connect(playbackTimer_, &QTimer::timeout, this, &MainWindow::playbackTick);

    // The alpha channel that lets the panels be translucent is only requested
    // when transparency is actually on — a fully opaque window by default, so a
    // fresh install gets no compositor transparency effects at all. Set before
    // the window is shown, which is why it is read here; a later change to a
    // translucent value turns it on in applyPanelOpacity.
    QSettings startupSettings;
    panelOpacity_ = PanelOpacity::load(startupSettings);
    if (panelOpacity_.anyTranslucent() ||
        themeByName(startupSettings.value(QStringLiteral("theme")).toString()).maxOpacity < 100) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

    mdi_ = new QMdiArea(this);
    mdi_->setViewMode(QMdiArea::SubWindowView);
    mdi_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdi_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    // Whenever a window becomes the active one — by clicking it, the tree, or
    // a keyboard switch — the edit box takes focus, so a switch always leaves
    // the caret where the user is about to type. And the window's network
    // becomes the active one, so input, the toolbar and the status bar follow
    // whichever window is in front, however it got there.
    connect(mdi_, &QMdiArea::subWindowActivated, this, [this](QMdiSubWindow* sub) {
        markActiveWindow(sub);
        if (sub == nullptr) {
            return;
        }
        if (auto* window = qobject_cast<ChatWindow*>(sub->widget())) {
            if (window->server() != nullptr) {
                active_ = window->server();
                updateConnectAction();
                updateStatusBar();
            }
            window->focusInput();
        }
    });

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    buildTree();
    splitter->addWidget(tree_);
    splitter->addWidget(mdi_);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({170, 930});
    setCentralWidget(splitter);

    buildMenus();
    buildToolBar();
    buildStatusBar();

    // A tray icon, only where the system has a tray to hold it, purely as the
    // surface for mention and private-message notifications. Clicking it
    // brings the window forward.
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        tray_ = new QSystemTrayIcon(windowIcon(), this);
        tray_->setToolTip(kDisplayName);
        connect(tray_, &QSystemTrayIcon::activated, this,
                [this](QSystemTrayIcon::ActivationReason) {
                    showNormal();
                    raise();
                    QMainWindow::activateWindow();
                });
        tray_->show();
    }

    // An ordinary subscriber, at the default priority: ahead of the transport
    // so that the interface never sees something the transport has already
    // acted on, and behind where scripts will sit.
    registerServer(servers_.front().get());

    // Created eagerly: there must always be somewhere for unrouted output to
    // land, including the very first connection diagnostic.
    static_cast<void>(statusWindow());
    setTheme(theme_);

    updateChecker_ = new UpdateChecker(this);
    downloadNet_ = new QNetworkAccessManager(this);
    connect(updateChecker_, &UpdateChecker::updateAvailable, this,
            [this](const UpdateInfo& info) {
                pendingUpdate_ = info;
                showUpdateMark(info);
            });
    // upToDate and checkFailed are intentionally silent: a background check
    // that finds nothing, or cannot reach the CDN, is not the user's problem
    // and has no business drawing the eye. The mark only ever appears; it
    // never flickers a "no news" of its own.

    // DCC file transfers. The sender and local-address callbacks read active_
    // at call time, so a transfer uses whichever network is in front; results
    // land in the status window.
    dccManager_ = new DccManager(
        this,
        [this](const QString& nick, const QString& body) {
            active_->session().privmsg(nick.toStdString(),
                                       "\x01" + body.toStdString() + "\x01");
        },
        [this]() { return active_->connection().localAddressV4(); });
    connect(dccManager_, &DccManager::status, this, [this](const QString& text) {
        appendTo(kStatusKey, LineKind::Server, QString(), text);
    });

#ifdef Q_OS_LINUX
    // A few seconds after the window is up, off the critical path of getting
    // connected. Fire-and-forget; the answer arrives on a signal. Linux only:
    // what the check finds, and installs, is the apt repository's .deb, and a
    // BSD build from source is updated by building the next one.
    QTimer::singleShot(4000, this, &MainWindow::checkForUpdate);

    // And once an hour thereafter, so a client left running for days still
    // learns about a new build without a restart. The check is silent unless
    // it finds something, and ignores a call while one is already in flight.
    auto* updateTimer = new QTimer(this);
    updateTimer->setInterval(60 * 60 * 1000);  // one hour
    connect(updateTimer, &QTimer::timeout, this, &MainWindow::checkForUpdate);
    updateTimer->start();
#endif

    // The theme chosen last time, restored — with its saved colour overrides,
    // which is why this runs even when no theme was ever picked (the default
    // theme can have been recoloured). A --light/--mirc/--northern flag on the
    // command line still overrides this afterwards, in main().
    QSettings settings;
    applyThemeNamed(settings.value(QStringLiteral("theme"), themeName_).toString());

    // Certificates the user chose to trust for good, from earlier runs.
    for (const QString& cert :
         settings.value(QStringLiteral("security/trustedCertificates")).toStringList()) {
        trustedCertificates_.insert(cert);
    }

    // The ignore list, matched against every incoming message.
    ignoreMasks_ = settings.value(QStringLiteral("ignore/masks")).toStringList();

    // Standing instructions to op or voice whoever matches, on join.
    autoRules_ = AutoRule::load();

    // Your nick and the other words that highlight a line.
    loadHighlights();


    // The last server we connected to, if there is one, so Connect can go
    // straight there.
    if (settings.contains(QStringLiteral("server/host"))) {
        lastHost_ = settings.value(QStringLiteral("server/host")).toString();
        lastPort_ = static_cast<std::uint16_t>(
            settings.value(QStringLiteral("server/port"), lastPort_).toUInt());
        lastUseTls_ = settings.value(QStringLiteral("server/tls"), lastUseTls_).toBool();
    }

    // Last of all, once every widget that has a say in the layout exists:
    // where the window sat when it was last closed.
    restoreWindowPlacement();

    // Scripts start once the window is up, so what they say on START has a
    // status window to land in.
    QTimer::singleShot(0, this, &MainWindow::initScripting);
}

MainWindow::~MainWindow() {
    for (const auto& server : servers_) {
        server->bus().unsubscribe(server->token);
    }
}

void MainWindow::registerServer(ServerConnection* server) {
    // The closure remembers which network it watches, so onEvent knows the
    // network an event belongs to without the event having to carry it.
    server->token = server->bus().observe(
        [this, server](const Event& event) { onEvent(server, event); });
#ifdef MIRACLE_HAVE_FISH
    server->setFishEnabled(moduleEnabled(QStringLiteral("fish")));
#endif

    connect(&server->connection(), &net::Connection::diagnostic, this,
            [this, server](const QString& text) {
                appendTo(server, kStatusKey, LineKind::Error, QString(), text);
            });

    server->connection().setCertificateConfirmation(
        [this](const QString& host, const QList<QSslError>& errors,
               const QSslCertificate& certificate) {
            return confirmCertificate(host, errors, certificate);
        });
}

void MainWindow::scheduleReconnect(ServerConnection* server) {
    if (server->userQuit || server->host.isEmpty()) {
        return;  // the drop was wanted, or there is nowhere to dial back
    }
    // 5s, 10s, 20s, 40s... capped at five minutes, so a server that stays down
    // is retried rarely rather than in a tight loop.
    const int attempt = server->reconnectAttempts++;
    const int delayMs = std::min(300, 5 << std::min(attempt, 6)) * 1000;
    appendTo(server, kStatusKey, LineKind::Server, QString(),
             tr("Reconnecting in %1s...").arg(delayMs / 1000));
    QTimer::singleShot(delayMs, this, [this, server]() {
        // Guard against the user having reconnected or quit in the meantime.
        if (server->userQuit || server->connection().isConnected()) {
            return;
        }
        appendTo(server, kStatusKey, LineKind::Server, QString(), tr("Reconnecting..."));
        // The drop emptied the session's channel list, but not ours: the
        // channels that were open go back on once the network registers. A
        // bouncer that has kept them joined treats the JOIN as a no-op.
        for (const QString& channel : server->channels) {
            if (!server->pendingJoins.contains(channel, Qt::CaseInsensitive)) {
                server->pendingJoins.append(channel);
            }
        }
        server->connection().connectToServer(server->host, server->port, server->tls);
    });
}

ServerConnection* MainWindow::addServer(SessionConfig config, const QString& displayName) {
    auto owned = std::make_unique<ServerConnection>(std::move(config));
    ServerConnection* server = owned.get();
    server->displayName = displayName;
    servers_.push_back(std::move(owned));

    registerServer(server);
    // A status window straight away, so its connection diagnostics and
    // numerics have somewhere to land, and make it the one in front.
    active_ = server;
    activateWindow(statusWindow(server));
    return server;
}

// --- construction ---------------------------------------------------------

void MainWindow::buildTree() {
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(12);
    tree_->setRootIsDecorated(true);
    tree_->setItemDelegate(new FrontRowDelegate(tree_));

    // A second column holding nothing but a close mark, on the network rows.
    // Drawn as an item rather than a widget per row: the tree is rebuilt on
    // every line that arrives, and a busy channel would spend that rebuild
    // making and destroying buttons. The windows beneath have no mark — one
    // stray click beside a channel's name should not be what leaves it — and
    // are left from their right-click menu instead.
    tree_->setColumnCount(2);
    // stretchLastSection is on by default and would hand the spare room to
    // the close column, squeezing the names into an ellipsis.
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

    // The row carries the window's own map key — network-scoped — so a click
    // finds the right window even when another network is the active one.
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (ChatWindow* window =
                windows_.value(item->data(0, Qt::UserRole).toString(), nullptr)) {
            activateWindow(window);
        }
    });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        const QString key = item->data(0, Qt::UserRole).toString();
        ChatWindow* window = windows_.value(key, nullptr);
        if (window == nullptr) {
            return;
        }
        if (column == 1 && !item->text(1).isEmpty()) {
            closeNetwork(window->server());  // only a network row carries the mark
            return;
        }
        activateWindow(window);
    });

    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = tree_->itemAt(pos);
        ChatWindow* window =
            item != nullptr ? windows_.value(item->data(0, Qt::UserRole).toString(), nullptr)
                            : nullptr;
        if (window == nullptr) {
            return;
        }
        // Held by pointer and key rather than by the window: the menu runs its
        // own event loop, and the window can be gone by the time it returns.
        ServerConnection* server = window->server();
        const QString target = window->target();
        QMenu menu(this);
        if (target.isEmpty()) {
            connect(menu.addAction(tr("&Disconnect and close")), &QAction::triggered, this,
                    [this, server]() {
                        if (ownsServer(server)) {
                            closeNetwork(server);
                        }
                    });
        } else if (window->kind() == WindowKind::Channel) {
            connect(menu.addAction(tr("&Leave %1").arg(target)), &QAction::triggered, this,
                    [this, server, target]() {
                        if (ownsServer(server)) {
                            leaveWindow(server, target);
                        }
                    });
        } else {
            connect(menu.addAction(tr("&Close")), &QAction::triggered, this,
                    [this, server, target]() {
                        if (ownsServer(server)) {
                            closeWindow(server, target);
                        }
                    });
        }
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    connect(file->addAction(tr("&Connect...")), &QAction::triggered, this,
            [this]() { showConnectDialog(); });
    connect(file->addAction(tr("Server &List...")), &QAction::triggered, this,
            [this]() { showServerList(); });
    connect(file->addAction(tr("&Disconnect")), &QAction::triggered, this, [this]() {
        // Drops the active network's link — a user-initiated quit, so its
        // windows stay open and it does not auto-reconnect. This is the toolbar
        // Connect button's old job, now that that button only opens the dialog.
        active_->userQuit = true;
        active_->session().quit(defaultQuitMessage());
        active_->connection().disconnectFromServer();
    });
    file->addSeparator();
    QAction* quit = file->addAction(tr("E&xit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    connect(view->addAction(tr("&Notes...")), &QAction::triggered, this,
            &MainWindow::showNotes);

    // Every beep and popup at once, a click away for a meeting or a film;
    // which of the two you get is in Settings. Re-read as the menu opens, in
    // case Settings changed it.
    QAction* notifications = view->addAction(tr("N&otifications"));
    notifications->setCheckable(true);
    const auto readNotifications = [notifications]() {
        notifications->setChecked(
            QSettings().value(QStringLiteral("notify/enabled"), true).toBool());
    };
    readNotifications();
    connect(view, &QMenu::aboutToShow, this, readNotifications);
    connect(notifications, &QAction::toggled, this, [](bool on) {
        QSettings().setValue(QStringLiteral("notify/enabled"), on);
    });

    QAction* clock = view->addAction(tr("&Clock"));
    clock->setCheckable(true);
    clock->setChecked(QSettings().value(QStringLiteral("clock/visible"), true).toBool());
    connect(clock, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("clock/visible"), on);
        if (statusClock_ != nullptr) {
            statusClock_->setVisible(on);
        }
    });

    QAction* scriptsAction = view->addAction(tr("Sc&ripts..."));
    scriptsAction->setShortcut(QKeySequence(Qt::ALT | Qt::Key_R));
    connect(scriptsAction, &QAction::triggered, this,
            [this]() { cmdScriptEditor(QString(), QString()); });

    QAction* settings = view->addAction(tr("&Settings..."));
    settings->setShortcut(QKeySequence::Preferences);
    settings->setMenuRole(QAction::PreferencesRole);
    connect(settings, &QAction::triggered, this, &MainWindow::openSettings);

    QMenu* oper = menuBar()->addMenu(tr("&Oper"));
    // Rebuilt as it opens: what it offers follows whether the active network
    // has made us an operator, and which window a command would answer in.
    connect(oper, &QMenu::aboutToShow, this, [this, oper]() { populateOperMenu(oper); });

    QMenu* window = menuBar()->addMenu(tr("&Window"));
    // Tiling and cascading are a choice of layout, and the client keeps to it
    // until a window is maximised again — see settleWindows.
    connect(window->addAction(tr("&Tile")), &QAction::triggered, this, [this]() {
        tiled_ = true;
        mdi_->tileSubWindows();
    });
    connect(window->addAction(tr("&Cascade")), &QAction::triggered, this, [this]() {
        tiled_ = true;
        mdi_->cascadeSubWindows();
    });
    window->addSeparator();
    QAction* next = window->addAction(tr("&Next"));
    next->setShortcut(QKeySequence::NextChild);
    connect(next, &QAction::triggered, mdi_, &QMdiArea::activateNextSubWindow);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    // Points at the same list /help prints, so the menu cannot fall behind
    // the commands the way a second hand-written list would.
    connect(help->addAction(tr("&Commands")), &QAction::triggered, this, [this]() {
        ChatWindow* active = activeWindow();
        showHelp(active == nullptr ? kStatusKey : active->target());
    });
    help->addSeparator();
    QAction* about = help->addAction(tr("&About MiracleIRC"));
    about->setMenuRole(QAction::AboutRole);
    connect(about, &QAction::triggered, this, [this]() {
        AboutDialog dialog(this);
        dialog.exec();
    });
}

void MainWindow::populateOperMenu(QMenu* menu) {
    menu->clear();
    const bool connected = active_ != nullptr && active_->session().registered();
    const bool oper = connected && active_->oper;

    // A question goes straight out; anything that needs a name, a mask or a
    // reason is put in the input line to be finished and sent with Enter —
    // the same bargain the nick list's Oper menu makes, so nothing that
    // removes people from a network leaves on one click.
    const auto run = [this](QMenu* into, const QString& label, const QString& name,
                            const QString& rest, bool enabled) {
        QAction* action = into->addAction(label);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, [this, name, rest]() {
            ChatWindow* window = activeWindow();
            runCommand(window == nullptr ? kStatusKey : window->target(), name, rest);
        });
    };
    const auto draft = [this](QMenu* into, const QString& label, const QString& text,
                              bool enabled) {
        QAction* action = into->addAction(label);
        action->setEnabled(enabled);
        connect(action, &QAction::triggered, this, [this, text]() {
            ChatWindow* window = activeWindow();
            if (window == nullptr) {
                window = statusWindow();
            }
            if (window != nullptr) {
                window->draftInput(text);
            }
        });
    };

    QMenu* info = menu->addMenu(tr("Server &info"));
    info->setEnabled(connected);
    run(info, tr("&Message of the day"), QStringLiteral("motd"), QString(), connected);
    run(info, tr("&Users and servers (LUSERS)"), QStringLiteral("lusers"), QString(),
        connected);
    run(info, tr("&Admin"), QStringLiteral("admin"), QString(), connected);
    run(info, tr("&Version"), QStringLiteral("version"), QString(), connected);
    run(info, tr("&Time"), QStringLiteral("time"), QString(), connected);
    run(info, tr("&Info"), QStringLiteral("info"), QString(), connected);
    run(info, tr("&Rules"), QStringLiteral("rules"), QString(), connected);
    info->addSeparator();
    run(info, tr("&Map"), QStringLiteral("map"), QString(), connected);
    run(info, tr("&Links"), QStringLiteral("links"), QString(), connected);

    menu->addSeparator();
    if (!oper) {
        draft(menu, tr("&Become an operator..."), QStringLiteral("/oper "), connected);
        menu->addSeparator();
        QAction* note = menu->addAction(connected ? tr("Not an operator on this network")
                                                  : tr("Not connected"));
        note->setEnabled(false);
        return;
    }

    QMenu* talk = menu->addMenu(tr("&Messages"));
    draft(talk, tr("&Wallops..."), QStringLiteral("/wallops "), true);
    draft(talk, tr("&Globops (all operators)..."), QStringLiteral("/globops "), true);
    draft(talk, tr("&Locops (this server's operators)..."), QStringLiteral("/locops "), true);
    draft(talk, tr("&Operwall..."), QStringLiteral("/operwall "), true);
    draft(talk, tr("&Adminwall (server admins)..."), QStringLiteral("/adminwall "), true);

    QMenu* bans = menu->addMenu(tr("&Bans"));
    draft(bans, tr("&Kill..."), QStringLiteral("/kill "), true);
    bans->addSeparator();
    draft(bans, tr("K-line (this server)..."), QStringLiteral("/kline "), true);
    draft(bans, tr("&G-line (network)..."), QStringLiteral("/gline "), true);
    draft(bans, tr("&Z-line (address)..."), QStringLiteral("/zline "), true);
    draft(bans, tr("&D-line (address)..."), QStringLiteral("/dline "), true);
    draft(bans, tr("&Shun..."), QStringLiteral("/shun "), true);
    draft(bans, tr("&Temporary shun..."), QStringLiteral("/tempshun "), true);
    draft(bans, tr("&Exception (E-line)..."), QStringLiteral("/eline "), true);
    draft(bans, tr("&X-line (real name)..."), QStringLiteral("/xline "), true);
    draft(bans, tr("&Reserve a nick or channel (RESV)..."), QStringLiteral("/resv "), true);
    QMenu* adminBans = bans->addMenu(tr("Only an admin can lift"));
    draft(adminBans, tr("Admin K-line..."), QStringLiteral("/adminkline "), true);
    draft(adminBans, tr("Admin D-line..."), QStringLiteral("/admindline "), true);
    draft(adminBans, tr("Admin RESV..."), QStringLiteral("/adminresv "), true);
    bans->addSeparator();
    draft(bans, tr("Lift a K-line..."), QStringLiteral("/unkline "), true);
    draft(bans, tr("Lift a G-line..."), QStringLiteral("/ungline "), true);
    draft(bans, tr("Remove matching bans (RMTKL)..."), QStringLiteral("/rmtkl "), true);
    bans->addSeparator();
    // STATS letters differ between servers; these mean the same on ratbox,
    // Unreal and InspIRCd.
    run(bans, tr("List K-lines"), QStringLiteral("stats"), QStringLiteral("k"), true);
    run(bans, tr("List G-lines"), QStringLiteral("stats"), QStringLiteral("g"), true);
    run(bans, tr("List spam filters"), QStringLiteral("spamfilter"), QString(), true);

    QMenu* users = menu->addMenu(tr("&Users"));
    draft(users, tr("Force &join (SAJOIN)..."), QStringLiteral("/sajoin "), true);
    draft(users, tr("Force &part (SAPART)..."), QStringLiteral("/sapart "), true);
    draft(users, tr("Change &nick (SANICK)..."), QStringLiteral("/sanick "), true);
    draft(users, tr("Set channel &modes (SAMODE)..."), QStringLiteral("/samode "), true);
    draft(users, tr("Change &host (CHGHOST)..."), QStringLiteral("/chghost "), true);
    draft(users, tr("Change &ident (CHGIDENT)..."), QStringLiteral("/chgident "), true);
    draft(users, tr("Change &real name (CHGNAME)..."), QStringLiteral("/chgname "), true);
    users->addSeparator();
    draft(users, tr("Set my &own host..."), QStringLiteral("/sethost "), true);

    QMenu* stats = menu->addMenu(tr("&Stats"));
    const std::pair<const char*, const char*> letters[] = {
        {"u", QT_TR_NOOP("&Uptime (u)")},
        {"o", QT_TR_NOOP("&Operator blocks (o)")},
        {"p", QT_TR_NOOP("Operators &online (p)")},
        {"l", QT_TR_NOOP("&Links and connections (l)")},
        {"m", QT_TR_NOOP("Command &usage (m)")},
        {"c", QT_TR_NOOP("&Connect blocks (c)")},
        {"i", QT_TR_NOOP("&Allow blocks (i)")},
        {"y", QT_TR_NOOP("&Classes (y)")},
    };
    for (const auto& [letter, label] : letters) {
        run(stats, tr(label), QStringLiteral("stats"), QString::fromLatin1(letter), true);
    }
    stats->addSeparator();
    draft(stats, tr("Other letter..."), QStringLiteral("/stats "), true);

    QMenu* server = menu->addMenu(tr("Se&rver"));
    run(server, tr("&Trace"), QStringLiteral("trace"), QString(), true);
    run(server, tr("&Modules (MODULE)"), QStringLiteral("smodule"), QString(), true);
    run(server, tr("Modules (MOD&LIST)"), QStringLiteral("modlist"), QString(), true);
    run(server, tr("Operators' &MOTD"), QStringLiteral("opermotd"), QString(), true);
    server->addSeparator();
    QMenu* rehash = server->addMenu(tr("&Rehash"));
    run(rehash, tr("&Config"), QStringLiteral("rehash"), QString(), true);
    // ratbox's options; Unreal spells its own with a dash (-motd, -ssl).
    for (const char* option : {"BANS", "MOTD", "OMOTD", "HELP", "DNS", "TKLINES", "TDLINES"}) {
        run(rehash, QString::fromLatin1(option), QStringLiteral("rehash"),
            QString::fromLatin1(option), true);
    }
    draft(server, tr("&Link a server (CONNECT)..."), QStringLiteral("/sconnect "), true);
    draft(server, tr("&Unlink a server (SQUIT)..."), QStringLiteral("/squit "), true);
    draft(server, tr("&Jump users to another server..."), QStringLiteral("/jumpserver "),
          true);
    server->addSeparator();
    // Both ask again before anything is sent.
    run(server, tr("Restart the server..."), QStringLiteral("restart"), QString(), true);
    run(server, tr("Shut the server &down..."), QStringLiteral("die"), QString(), true);
}

void MainWindow::buildToolBar() {
    // mIRC's toolbar is icons, not words, and this is the near end of it:
    // Connect, Options, the channel list, and Favourites. Icons only, with
    // the name in the tooltip — the same bargain mIRC strikes.
    auto* bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(22, 22));

    // Connect always opens the Connect dialog — even while connected, because
    // that is how a second (or third) network is opened. The dialog's "open in
    // a new network" box is ticked for you when the current network is busy.
    // Disconnecting is the File menu's job, not this button's.
    connectAction_ = bar->addAction(toolIcon(QStringLiteral("connect")),
                                    tr("Connect"));
    connect(connectAction_, &QAction::triggered, this,
            [this]() { showConnectDialog(); });
    updateConnectAction();

    bar->addSeparator();

    QAction* options = bar->addAction(toolIcon(QStringLiteral("options")),
                                      tr("Options"));
    options->setToolTip(tr("Options"));
    connect(options, &QAction::triggered, this, &MainWindow::openSettings);

    QAction* channels = bar->addAction(toolIcon(QStringLiteral("channels")),
                                       tr("Channel List"));
    channels->setToolTip(tr("Channel list (/list)"));
    connect(channels, &QAction::triggered, this, &MainWindow::requestChannelList);

    auto* uploadButton = new QToolButton(bar);
    uploadButton->setIcon(toolIcon(QStringLiteral("upload")));
    uploadButton->setToolTip(tr("Share a picture or a file"));
    uploadButton->setPopupMode(QToolButton::InstantPopup);
    auto* uploadMenu = new QMenu(uploadButton);
    connect(uploadMenu->addAction(tr("Screenshot: pick a &region...")), &QAction::triggered,
            this, &MainWindow::shootRegion);
    connect(uploadMenu->addAction(tr("Screenshot: the whole &desktop")), &QAction::triggered,
            this, &MainWindow::shootDesktop);
    connect(uploadMenu->addAction(tr("Screenshot: &this window")), &QAction::triggered, this,
            &MainWindow::shootThisWindow);
    uploadMenu->addSeparator();
    connect(uploadMenu->addAction(tr("Upload a &file...")), &QAction::triggered, this,
            &MainWindow::uploadFromDisk);
    uploadButton->setMenu(uploadMenu);
    uploadAction_ = bar->addWidget(uploadButton);

    QAction* notes = bar->addAction(toolIcon(QStringLiteral("notes")), tr("Notes"));
    notes->setToolTip(tr("Notes — a scratch pad kept beside the configuration"));
    connect(notes, &QAction::triggered, this, &MainWindow::showNotes);

    bar->addSeparator();

    // Favourites is a button with a menu hanging off it: the icon opens the
    // list, and there is no primary action behind it, so the whole button is
    // the dropdown.
    favouritesButton_ = new QToolButton(this);
    favouritesButton_->setIcon(toolIcon(QStringLiteral("favourites")));
    favouritesButton_->setToolTip(tr("Favourites"));
    favouritesButton_->setPopupMode(QToolButton::InstantPopup);
    favouritesButton_->setAutoRaise(true);
    auto* menu = new QMenu(favouritesButton_);
    favouritesButton_->setMenu(menu);
    // Rebuilt each time it opens, so it always reflects what is saved and
    // which window is current without being kept in step from elsewhere.
    connect(menu, &QMenu::aboutToShow, this, &MainWindow::rebuildFavouritesMenu);
    bar->addWidget(favouritesButton_);
}

void MainWindow::updateConnectAction() {
    if (connectAction_ == nullptr) {
        return;
    }
    // Always the Connect face; the button opens the dialog in every state. The
    // tooltip is the only thing that shifts, to say that clicking now adds a
    // network rather than replacing the one you are on.
    connectAction_->setIcon(toolIcon(QStringLiteral("connect")));
    connectAction_->setText(tr("Connect"));
    connectAction_->setToolTip(active_->connection().isConnected()
                                   ? tr("Connect to another network")
                                   : tr("Connect to a server"));
}

void MainWindow::requestChannelList() {
    if (!active_->session().registered()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Not connected — /list needs a server."));
        return;
    }
    if (channelList_ == nullptr) {
        channelList_ = new ChannelListDialog(this);
        connect(channelList_, &ChannelListDialog::joinRequested, this,
                [this](const QString& channel) { active_->session().join(channel.toStdString()); });
    }
    // While this window is open, the LIST reply fills it instead of the status
    // window (see showListNumeric).
    channelList_->beginList();
    channelList_->show();
    channelList_->raise();
    channelList_->activateWindow();
    active_->session().sendCommand("LIST", {});
}

void MainWindow::buildStatusBar() {
    statusNick_ = new QLabel(this);
    statusServer_ = new QLabel(this);
    statusLag_ = new QLabel(this);

    // The update mark lives on the left, where the eye lands last, not among
    // the permanent widgets on the right that report live connection state.
    // It is a link label rather than a button so it can carry rich text
    // (a small triangle, the version) and report a click through
    // linkActivated without a custom widget — and it stays hidden until there
    // is news, so an up-to-date client shows nothing at all.
    statusUpdate_ = new QLabel(this);
    statusUpdate_->setTextFormat(Qt::RichText);
    statusUpdate_->setTextInteractionFlags(Qt::LinksAccessibleByMouse |
                                           Qt::LinksAccessibleByKeyboard);
    statusUpdate_->setCursor(Qt::PointingHandCursor);
    statusUpdate_->hide();
    connect(statusUpdate_, &QLabel::linkActivated, this,
            [this](const QString& link) {
                if (link == QLatin1String("update")) {
                    startUpdateDownload();
                }
            });

    statusBar()->addWidget(statusUpdate_);
    statusBar()->addPermanentWidget(statusServer_);
    statusBar()->addPermanentWidget(statusNick_);
    statusBar()->addPermanentWidget(statusLag_);

    // The clock: quiet, at the far end, in the dim colour the timestamps use
    // (see applyTheme), and a button only so that a click shows the month.
    statusClock_ = new QToolButton(this);
    statusClock_->setAutoRaise(true);
    statusClock_->setCursor(Qt::PointingHandCursor);
    statusClock_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    connect(statusClock_, &QToolButton::clicked, this, &MainWindow::showCalendar);
    clockTimer_ = new QTimer(this);
    clockTimer_->setSingleShot(true);
    connect(clockTimer_, &QTimer::timeout, this, &MainWindow::tickClock);
    statusBar()->addPermanentWidget(statusClock_);
    statusClock_->setVisible(QSettings().value(QStringLiteral("clock/visible"), true).toBool());
    tickClock();

    updateStatusBar();
}

void MainWindow::tickClock() {
    const QDateTime now = QDateTime::currentDateTime();
    const QLocale locale;
    // "sön 13 dec  09:14" — the day and date short, the time as the
    // timestamps in the scrollback show it.
    statusClock_->setText(locale.toString(now, QStringLiteral("ddd d MMM")) +
                          QStringLiteral("  ") + now.toString(QStringLiteral("HH:mm")));
    statusClock_->setToolTip(locale.toString(now.date(), QLocale::LongFormat));
    // To the next whole minute, plus a little so the tick lands after it, not
    // a hair before: a timer that drifts early would show 09:13 for a second
    // minute.
    const int intoMinute = now.time().second() * 1000 + now.time().msec();
    clockTimer_->start(60'000 - intoMinute + 50);
}

void MainWindow::showCalendar() {
    auto* popup = new QCalendarWidget(this);
    popup->setWindowFlags(Qt::Popup);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setGridVisible(false);
    popup->setVerticalHeaderFormat(QCalendarWidget::ISOWeekNumbers);
    popup->setFirstDayOfWeek(QLocale().firstDayOfWeek());
    popup->setSelectedDate(QDate::currentDate());
    popup->adjustSize();
    // Above the clock and flush with its right edge, kept on the screen.
    const QPoint corner = statusClock_->mapToGlobal(QPoint(statusClock_->width(), 0));
    QPoint at(corner.x() - popup->width(), corner.y() - popup->height());
    if (const QScreen* screen = statusClock_->screen()) {
        const QRect area = screen->availableGeometry();
        at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - popup->width())));
        at.setY(std::max(at.y(), area.top()));
    }
    popup->move(at);
    popup->show();
}

Theme MainWindow::themeByName(const QString& name) {
    if (name == QStringLiteral("light")) {
        return Theme::light();
    }
    if (name == QStringLiteral("mirc")) {
        return Theme::mirc();
    }
    // "neon" is retired; anyone still on it lands on NorthernIRC, which
    // replaced it.
    if (name == QStringLiteral("northern") || name == QStringLiteral("neon")) {
        return Theme::northern();
    }
    if (name == QStringLiteral("transparent")) {
        return Theme::transparent();
    }
    return Theme::dark();
}

void MainWindow::applyThemeNamed(const QString& name) {
    // Migrate the retired "neon" name to its replacement so a saved selection
    // carries over rather than falling back to dark.
    themeName_ = name == QStringLiteral("neon") ? QStringLiteral("northern") : name;
    QSettings().setValue(QStringLiteral("theme"), themeName_);
    setTheme(themeWithOverrides(themeName_));
}

Theme MainWindow::themeWithOverrides(const QString& name) const {
    Theme theme = themeByName(name);
    QSettings settings;
    settings.beginGroup(QStringLiteral("colors"));
    settings.beginGroup(name);
    for (const Theme::ColorRole& role : Theme::colorRoles()) {
        const QString key = QString::fromLatin1(role.id);
        if (settings.contains(key)) {
            const QColor colour = settings.value(key).value<QColor>();
            if (colour.isValid()) {
                theme.*(role.member) = colour;
            }
        }
    }
    settings.endGroup();
    settings.endGroup();

    // A chosen font overrides the theme's own, and survives a theme change:
    // picking mIRC should not silently take Fixedsys back. An unset family or
    // size leaves the theme's choice standing.
    const QString family = settings.value(QStringLiteral("font/family")).toString();
    if (!family.isEmpty()) {
        theme.font.setFamilies({family});
    }
    const int size = settings.value(QStringLiteral("font/size"), 0).toInt();
    if (size > 0) {
        theme.font.setPointSize(size);
    }
    return theme;
}

void MainWindow::setColorOverride(const QString& roleId, const QColor& color) {
    const QString key =
        QStringLiteral("colors/%1/%2").arg(themeName_, roleId);
    QSettings settings;
    if (color.isValid()) {
        settings.setValue(key, color);
    } else {
        settings.remove(key);
    }
    // Rebuild from the base plus every override, so one changed role is applied
    // without disturbing the others.
    setTheme(themeWithOverrides(themeName_));
}

void MainWindow::resetThemeColors() {
    QSettings settings;
    settings.remove(QStringLiteral("colors/%1").arg(themeName_));
    setTheme(themeWithOverrides(themeName_));
}

void MainWindow::showNotes() {
    // Made once and kept: closing it is hiding it, so the window comes back
    // where it was with the cursor where it was left.
    if (notesWindow_ == nullptr) {
        notesWindow_ = new NotesWindow(this);
        notesWindow_->setTheme(theme_);
    }
    notesWindow_->show();
    notesWindow_->raise();
    notesWindow_->activateWindow();
}

namespace {

/// How long to stay out of the picture before grabbing it. Hiding a window
/// is a request to the window manager, not an instant: at 250ms the desktop
/// behind had not been repainted yet and the client was still in its own
/// screenshot. Long enough to be gone, short enough not to feel like a wait.
constexpr int kHideForShotMs = 500;

}  // namespace

void MainWindow::uploadFromDisk() {
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Upload a file"), QDir::homePath(),
        tr("Pictures (*.png *.jpg *.jpeg *.gif *.webp *.avif *.svg *.bmp);;"
           "Everything the host takes (*.png *.jpg *.jpeg *.gif *.webp *.avif *.svg *.bmp "
           "*.mp4 *.webm *.mov *.mp3 *.ogg *.wav *.flac *.pdf *.zip *.gz *.tar *.xz *.zst);;"
           "All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Could not read %1: %2").arg(path, file.errorString()));
        return;
    }
    const QByteArray bytes = file.readAll();
    uploadBytes(bytes, QFileInfo(path).fileName(),
                QMimeDatabase().mimeTypeForFileNameAndData(path, bytes).name());
}

void MainWindow::shootRegion() {
    // Out of the way first: what is being shared is almost never this window,
    // and the frozen picture the overlay selects from is taken after the hide.
    hide();
    QTimer::singleShot(kHideForShotMs, this, [this]() {
        const QPixmap shot = ScreenshotOverlay::pick();
        show();
        raise();
        QMainWindow::activateWindow();  // the overload below takes a ChatWindow
        uploadImage(shot);
    });
}

void MainWindow::shootDesktop() {
    hide();
    QTimer::singleShot(kHideForShotMs, this, [this]() {
        const QPixmap shot = grabDesktop();
        show();
        raise();
        QMainWindow::activateWindow();  // the overload below takes a ChatWindow
        uploadImage(shot);
    });
}

void MainWindow::shootThisWindow() {
    uploadImage(grab());
}

void MainWindow::uploadImage(const QPixmap& shot) {
    if (shot.isNull()) {
        return;  // cancelled, or a platform that will not let us grab
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    // PNG: a screenshot is flat colour and text, which PNG keeps sharp and
    // JPEG smears. The host names the file itself anyway.
    shot.save(&buffer, "PNG");
    buffer.close();
    uploadBytes(bytes,
                QStringLiteral("screenshot-%1.png")
                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))),
                QStringLiteral("image/png"));
}

void MainWindow::uploadBytes(const QByteArray& bytes, const QString& filename,
                             const QString& type) {
    if (uploader_ == nullptr) {
        uploader_ = new MediaUploader(this);
        connect(uploader_, &MediaUploader::uploaded, this, [this](const QUrl& url) {
            if (uploadAction_ != nullptr) {
                uploadAction_->setEnabled(true);
            }
            statusBar()->showMessage(tr("Uploaded: %1").arg(url.toString()), 8000);
            deliverUploadedLink(url);
        });
        connect(uploader_, &MediaUploader::failed, this, [this](const QString& reason) {
            if (uploadAction_ != nullptr) {
                uploadAction_->setEnabled(true);
            }
            statusBar()->clearMessage();
            appendTo(activeWindow() != nullptr ? activeWindow()->target() : kStatusKey,
                     LineKind::Error, QString(), tr("Upload failed: %1").arg(reason));
        });
        connect(uploader_, &MediaUploader::progress, this, [this](qint64 sent, qint64 total) {
            if (total > 0) {
                statusBar()->showMessage(tr("Uploading... %1%").arg(sent * 100 / total));
            }
        });
    }

    QString problem;
    if (!uploader_->upload(bytes, filename, type, &problem)) {
        appendTo(activeWindow() != nullptr ? activeWindow()->target() : kStatusKey,
                 LineKind::Error, QString(), problem);
        return;
    }
    if (uploadAction_ != nullptr) {
        uploadAction_->setEnabled(false);
    }
    statusBar()->showMessage(tr("Uploading %1...").arg(filename));
}

void MainWindow::deliverUploadedLink(const QUrl& url) {
    ChatWindow* window = activeWindow();
    // What the media host answered goes into the edit box or straight onto
    // the channel, so it has to be a web address and nothing else. Anything
    // beginning with a slash would otherwise be run as a command.
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || url.host().isEmpty() ||
        (scheme != QLatin1String("https") && scheme != QLatin1String("http"))) {
        appendTo(window != nullptr ? window->target() : kStatusKey, LineKind::Error, QString(),
                 tr("Upload failed: the media host answered with something that is not a link."));
        return;
    }
    const QString link = QString::fromLatin1(url.toEncoded());

    // Into the edit box by default, at the caret, so a caption can be typed
    // around it before it goes anywhere. Sending at once is a setting for
    // people who never want the extra keystroke.
    if (window == nullptr || window->target().isEmpty() ||
        !QSettings().value(QStringLiteral("media/sendAtOnce"), false).toBool()) {
        if (window != nullptr) {
            window->insertIntoInput(link);
        } else {
            QApplication::clipboard()->setText(link);
            statusBar()->showMessage(tr("Link copied: %1").arg(link), 8000);
        }
        return;
    }
    handleInput(window->target(), link);
}

void MainWindow::openSettings() {
    SettingsDialog dialog(this, themeName_, theme_);

    // A theme pick, a colour tweak and a reset all apply live behind the still
    // open dialog; after each, the Colors swatches are repainted so they keep
    // matching what is on screen. Both entry points — menu and toolbar — come
    // through here, so the wiring cannot be forgotten on one of them.
    connect(&dialog, &SettingsDialog::themeChosen, this, [this, &dialog](const QString& name) {
        applyThemeNamed(name);
        dialog.showThemeColors(theme_);
    });
    connect(&dialog, &SettingsDialog::colorChosen, this,
            [this, &dialog](const QString& roleId, const QColor& color) {
                setColorOverride(roleId, color);
                dialog.showThemeColors(theme_);
            });
    connect(&dialog, &SettingsDialog::colorsReset, this, [this, &dialog]() {
        resetThemeColors();
        dialog.showThemeColors(theme_);
    });
    connect(&dialog, &SettingsDialog::autoRulesChanged, this,
            [this]() { autoRules_ = AutoRule::load(); });
    connect(&dialog, &SettingsDialog::ignoreListChanged, this, [this]() {
        ignoreMasks_ = QSettings().value(QStringLiteral("ignore/masks")).toStringList();
    });
    connect(&dialog, &SettingsDialog::highlightsChanged, this, &MainWindow::loadHighlights);
    connect(&dialog, &SettingsDialog::modulesChanged, this, &MainWindow::applyModules);
    connect(&dialog, &SettingsDialog::fontChanged, this, [this]() {
        // The font is folded in by themeWithOverrides, so re-applying the
        // current theme is what puts it on screen.
        applyThemeNamed(themeName_);
    });
    connect(&dialog, &SettingsDialog::opacityChanged, this, [this](PanelOpacity opacity) {
        panelOpacity_ = opacity;
        applyPanelOpacity();
    });

    dialog.exec();
}

void MainWindow::setTheme(Theme theme) {
    theme_ = std::move(theme);
    for (ChatWindow* window : windows_) {
        window->setTheme(theme_);
    }
    if (notesWindow_ != nullptr) {
        notesWindow_->setTheme(theme_);
    }

    // The whole application takes the theme's colours, not just the chat
    // windows: menus, toolbar, dialogs, the member list and the status bar all
    // follow. Applied to the application palette (the app runs the Fusion
    // style, which honours it fully), so every widget and dialog inherits it.
    const QColor& bg = theme_.background;
    const QColor& fg = theme_.foreground;
    const bool dark = bg.lightness() < 128;
    const QColor panel = dark ? bg.lighter(120) : bg.darker(106);
    const QColor disabled = theme_.dim;

    QPalette palette;
    palette.setColor(QPalette::Window, bg);
    palette.setColor(QPalette::WindowText, fg);
    palette.setColor(QPalette::Base, bg);
    palette.setColor(QPalette::AlternateBase, panel);
    palette.setColor(QPalette::Text, fg);
    palette.setColor(QPalette::Button, panel);
    palette.setColor(QPalette::ButtonText, fg);
    palette.setColor(QPalette::BrightText, Qt::white);
    palette.setColor(QPalette::ToolTipBase, panel);
    palette.setColor(QPalette::ToolTipText, fg);
    palette.setColor(QPalette::PlaceholderText, theme_.dim);
    palette.setColor(QPalette::Link, theme_.link);
    palette.setColor(QPalette::Highlight, theme_.selection);
    palette.setColor(QPalette::HighlightedText, theme_.selectionText);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabled);
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    QApplication::setPalette(palette);
    setPalette(palette);

    QPalette treePalette = palette;
    treePalette.setColor(QPalette::Base, bg);
    treePalette.setColor(QPalette::Text, fg);
    tree_->setPalette(treePalette);
    tree_->setFont(theme_.font);

    mdi_->setBackground(QBrush(dark ? bg.darker(115) : bg.darker(103)));
    refreshTree();

    // A theme change repaints the tree and MDI opaque; put the translucency
    // back on top.
    applyPanelOpacity();
}

PanelOpacity MainWindow::effectiveOpacity() const {
    PanelOpacity opacity = panelOpacity_;
    opacity.serverList = std::min(opacity.serverList, theme_.maxOpacity);
    opacity.chat = std::min(opacity.chat, theme_.maxOpacity);
    opacity.nickList = std::min(opacity.nickList, theme_.maxOpacity);
    return opacity;
}

void MainWindow::applyPanelOpacity() {
    const auto alphaOf = [](int percent) { return std::clamp(percent, 0, 100) * 255 / 100; };
    const PanelOpacity opacity = effectiveOpacity();
    const int treeAlpha = alphaOf(opacity.serverList);
    const int chatAlpha = alphaOf(opacity.chat);

    // Turn the alpha channel on the first time transparency is enabled. The
    // visual is picked when the native window is created and cannot be
    // changed afterwards, so a window that is already up must be destroyed
    // and built again — hiding and showing it keeps the same 24-bit visual it
    // was born with, and the panels then paint their alpha onto a window that
    // cannot be see-through at all, which only looks dark. The geometry is
    // carried across by hand because the new window is a new window to the
    // window manager. It is left on for the session after that; a fresh start
    // with 100% saved is opaque from the outset.
    if (opacity.anyTranslucent() && !testAttribute(Qt::WA_TranslucentBackground)) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        if (isVisible()) {
            const QRect where = geometry();
            hide();
            destroy();
            create();
            setGeometry(where);
            show();
        }
    }

    // The server list.
    QPalette treePalette = tree_->palette();
    QColor treeBase = treePalette.color(QPalette::Base);
    treeBase.setAlpha(treeAlpha);
    treePalette.setColor(QPalette::Base, treeBase);
    tree_->setPalette(treePalette);

    // The viewport fills its own background from Base, at whatever alpha that
    // colour now carries. It must never claim to paint every pixel: an item
    // view paints only the rows it draws, so on that claim Qt skips the erase
    // and whatever stood there before — an old server or channel name — stays
    // on screen underneath the new one.
    tree_->viewport()->setAttribute(Qt::WA_OpaquePaintEvent, false);
    tree_->viewport()->setAutoFillBackground(true);

    // The empty MDI backdrop behind the windows. QMdiArea paints it in its own
    // paint event, so the viewport must not auto-fill first: that fill comes
    // from the palette's opaque Base, and every translucent panel sitting on
    // the area would blend onto it instead of onto the desktop.
    QColor mdiColor = theme_.background.darker(theme_.background.lightness() < 128 ? 115 : 103);
    mdiColor.setAlpha(chatAlpha);
    mdi_->setBackground(QBrush(mdiColor));
    mdi_->viewport()->setAutoFillBackground(false);
    mdi_->viewport()->setAttribute(Qt::WA_OpaquePaintEvent, false);

    // Each window's scrollback, edit box and member list.
    for (ChatWindow* window : windows_) {
        window->setPanelOpacity(opacity);
    }

    // The status bar is chrome, not a panel: it stays solid. Once the window
    // carries an alpha channel it paints no background of its own, so a bar
    // that does not fill its own would let the desktop through — which it
    // did, under the update mark and the server and nick it shows.
    if (QWidget* bar = statusBar()) {
        QPalette solid = bar->palette();
        QColor window = theme_.background;
        window.setAlpha(255);
        solid.setColor(QPalette::Window, window);
        bar->setPalette(solid);
        bar->setAutoFillBackground(true);
    }
    if (statusClock_ != nullptr) {
        QPalette dim = statusClock_->palette();
        dim.setColor(QPalette::ButtonText, theme_.dim);
        statusClock_->setPalette(dim);
    }

    // The central area must not paint an opaque backdrop of its own, or the
    // translucent panels would sit on solid colour rather than the desktop.
    // The splitter paints no background at all, so it can never claim opaque
    // paints either — the strip around the handle would go unerased.
    if (auto* central = centralWidget()) {
        central->setAttribute(Qt::WA_OpaquePaintEvent, false);
    }
    update();
}

// --- windows --------------------------------------------------------------

QString MainWindow::key(const QString& target) const {
    return qs(fold(target.toStdString(), active_->session().network().caseMapping()));
}

QString MainWindow::windowKey(ServerConnection* server, const QString& target) const {
    // Scoped to the network, so #foo on one network and #foo on another are
    // two windows. The network's tag comes first; an empty target is that
    // network's own status window.
    const QString tag = QString::number(reinterpret_cast<quintptr>(server), 16);
    if (target.isEmpty()) {
        return tag;
    }
    return tag + QLatin1Char('\x1f') +
           qs(fold(target.toStdString(), server->session().network().caseMapping()));
}

ChatWindow* MainWindow::statusWindow(ServerConnection* server) {
    if (ChatWindow* existing = windows_.value(windowKey(server, QString()), nullptr)) {
        return existing;
    }
    return openWindow(server, QString(), WindowKind::Status);
}
ChatWindow* MainWindow::statusWindow() { return statusWindow(active_); }

ChatWindow* MainWindow::findWindow(ServerConnection* server, const QString& target) const {
    return windows_.value(windowKey(server, target), nullptr);
}
ChatWindow* MainWindow::findWindow(const QString& target) const {
    return findWindow(active_, target);
}

ChatWindow* MainWindow::openWindow(ServerConnection* server, const QString& target,
                                   WindowKind kind, bool background) {
    const QString mapKey = windowKey(server, target);
    if (ChatWindow* existing = windows_.value(mapKey, nullptr)) {
        return existing;
    }
    QMdiSubWindow* wasInFront = mdi_->currentSubWindow();

    auto* window = new ChatWindow(kind, target, this);
    window->setServer(server);
    window->setOper(server->oper);
    window->setTheme(theme_);
    window->setPanelOpacity(effectiveOpacity());  // match the window to the current setting
    window->chatView()->setChannelTypes(
        qs(std::string(server->session().network().isupport().chanTypes())));
    // Which words in a line are people, for making them clickable: the
    // members of a channel as they are when the line arrives, or the one
    // person a query is with.
    window->chatView()->setNickResolver([server, target, kind](const QString& word) {
        const Network& network = server->session().network();
        if (kind == WindowKind::Query) {
            return iequals(word.toStdString(), target.toStdString(), network.caseMapping());
        }
        const Channel* channel = network.channel(target.toStdString());
        return channel != nullptr &&
               channel->findUser(word.toStdString(), network.caseMapping()) != nullptr;
    });

    connect(window, &ChatWindow::inputSubmitted, this, &MainWindow::handleInput);
    connect(window, &ChatWindow::activityChanged, this, &MainWindow::refreshTree);
    connect(window, &ChatWindow::imagePasted, this,
            [this](const QImage& image) { uploadImage(QPixmap::fromImage(image)); });
    connect(window, &ChatWindow::leaveRequested, this,
            [this, server](const QString& where) { leaveWindow(server, where); });
    connect(window, &ChatWindow::banListRequested, this,
            [this, server](const QString& channel) { openBanList(server, channel); });
    connect(window, &ChatWindow::topicChangeRequested, this,
            [this, server](const QString& where, const QString& topic) {
                ServerConnection* previous = active_;
                active_ = server;
                active_->session().sendCommand(
                    "TOPIC", {where.toStdString(), topic.toStdString()}, true);
                active_ = previous;
            });
    connect(window, &ChatWindow::linkActivated, this,
            [](const QString& url) { QDesktopServices::openUrl(QUrl(url)); });
    if (kind == WindowKind::Channel || kind == WindowKind::Query) {
        connect(window, &ChatWindow::contextMenuAboutToShow, this,
                [this, server](const QString& where, QMenu* menu) {
                    menu->addSeparator();
                    const QString key = windowKey(server, where);
                    if (playbacks_.contains(key)) {
                        QAction* stop = menu->addAction(
                            tr("&Stop Playing %1").arg(playbacks_.value(key).name));
                        connect(stop, &QAction::triggered, this, [this, key]() {
                            stopPlayback(key);
                        });
                        return;
                    }
                    QAction* play = menu->addAction(tr("&Play Text File..."));
                    play->setToolTip(tr("Send a file, ASCII art and all, a line at a time"));
                    connect(play, &QAction::triggered, this, [this, server, where]() {
                        // Out of the menu's own event loop before a dialog
                        // opens on top of it.
                        QTimer::singleShot(0, this, [this, server, where]() {
                            choosePlaybackFile(server, where);
                        });
                    });
                });
    }
    connect(window, &ChatWindow::queryRequested, this, [this, server](const QString& nick) {
        activateWindow(openWindow(server, nick, WindowKind::Query));
    });
    connect(window, &ChatWindow::whoisRequested, this, [this, window](const QString& nick) {
        runWhois(window->target(), nick);
    });
    connect(window, &ChatWindow::nickCommand, this,
            [this, server](const QString& chan, const QString& name, const QString& rest) {
                // The member list acts on the window's own network, so the
                // command is routed there rather than to whichever is active.
                active_ = server;
                runCommand(chan, name, rest);
            });

    QMdiSubWindow* sub = mdi_->addSubWindow(window);
    sub->setWindowTitle(kind == WindowKind::Status ? tr("Status") : target);
    sub->setAttribute(Qt::WA_DeleteOnClose, false);
    sub->resize(760, 480);
    // Maximising a window by hand is the way back from Tile or Cascade.
    connect(sub, &QMdiSubWindow::windowStateChanged, this,
            [this](Qt::WindowStates, Qt::WindowStates now) {
                if (now.testFlag(Qt::WindowMaximized)) {
                    tiled_ = false;
                }
            });
    // Maximised, as mIRC does. With a window tree to switch between them,
    // cascaded children mostly get in each other's way — and a cascade
    // quickly places them partly outside the frame, which is worse than
    // giving each one the whole area. Unless the windows have been tiled,
    // when a new one joins them at its normal size.
    if (tiled_) {
        sub->show();
    } else {
        sub->showMaximized();
    }

    windows_.insert(mapKey, window);
    subWindows_.insert(mapKey, sub);
    // Showing a sub-window makes it the active one; in the background, the
    // window that was in front is given its place back.
    if (background && wasInFront != nullptr) {
        mdi_->setActiveSubWindow(wasInFront);
        settleWindows();
    }
    refreshTree();
    return window;
}
ChatWindow* MainWindow::openWindow(const QString& target, WindowKind kind) {
    return openWindow(active_, target, kind);
}

void MainWindow::appendInFront(ServerConnection* server, LineKind kind, const QString& source,
                               const QString& text) {
    const QMdiSubWindow* current = mdi_->currentSubWindow();
    const auto* front =
        current != nullptr ? qobject_cast<const ChatWindow*>(current->widget()) : nullptr;
    if (front == nullptr || front->server() == nullptr) {
        appendTo(server, kStatusKey, kind, source, text);
    } else if (front->server() == server) {
        appendTo(server, front->target(), kind, source, text);
    } else {
        appendTo(front->server(), front->target(), kind, source,
                 QStringLiteral("\x03" "14[%1]\x0f ").arg(server->displayName) + text);
    }
}

bool MainWindow::ownsServer(const ServerConnection* server) const {
    for (const auto& owned : servers_) {
        if (owned.get() == server) {
            return true;
        }
    }
    return false;  // closed while a timer was still holding a pointer to it
}

void MainWindow::flushPendingJoins(ServerConnection* server) {
    if (server == nullptr || server->pendingJoins.isEmpty()) {
        return;
    }
    const QString reached = qs(std::string(server->session().network().name()));
    if (!server->expectedNetwork.isEmpty() && reached.isEmpty()) {
        return;  // not yet: the caller arranges to come back
    }

    // Restored joins go only to the network they were saved on. A bouncer
    // picks the network from the credentials it is given, and when those do
    // not single one out, every connection lands on the same network — at
    // which point joining each saved list would put every network's channels
    // on that one. Better to join nothing and say why.
    if (!server->expectedNetwork.isEmpty() &&
        reached.compare(server->expectedNetwork, Qt::CaseInsensitive) != 0) {
        appendTo(server, kStatusKey, LineKind::Error, QString(),
                 tr("Expected %1 but this connection reached %2, so the %3 channels saved "
                    "for %1 were not rejoined here. Give each network its own login "
                    "(File → Connect, the User field — a bouncer wants something like "
                    "\"you/%1\").")
                     .arg(server->expectedNetwork, reached)
                     .arg(server->pendingJoins.size()));
    } else {
        for (const QString& channel : server->pendingJoins) {
            server->session().join(channel.toStdString());
        }
    }
    server->pendingJoins.clear();
    server->expectedNetwork.clear();
}

void MainWindow::closeNetwork(ServerConnection* server) {
    if (server == nullptr) {
        return;
    }
    // Say goodbye if there is anyone to say it to, and do not dial back: a
    // network closed by hand is closed on purpose.
    server->userQuit = true;
    scheduleSessionSave();
    if (server->connection().isConnected()) {
        server->session().quit(defaultQuitMessage());
        server->connection().flush();
        server->connection().disconnectFromServer();
    }

    // The last network stays, emptied: the client needs somewhere for its own
    // output to go, and a window with no status window at all has nowhere to
    // report the next failure.
    const bool lastOne = servers_.size() <= 1;

    // Copied first — closeWindow mutates windows_, which is being walked.
    QStringList targets;
    for (auto it = windows_.constBegin(); it != windows_.constEnd(); ++it) {
        if (it.value()->server() == server && !it.value()->target().isEmpty()) {
            targets.append(it.value()->target());
        }
    }
    for (const QString& target : targets) {
        closeWindow(server, target);
    }

    if (lastOne) {
        server->displayName.clear();
        refreshTree();
        updateStatusBar();
        return;
    }

    // And the status window, then the network itself.
    const QString statusKey = windowKey(server, QString());
    if (QMdiSubWindow* sub = subWindows_.take(statusKey)) {
        removeSubWindow(sub);
    }
    if (ChatWindow* window = windows_.take(statusKey)) {
        window->deleteLater();
    }

    server->bus().unsubscribe(server->token);
    if (scripts_) {
        scripts_->stopTimers(reinterpret_cast<std::uintptr_t>(server));
    }
    const bool wasActive = active_ == server;
    for (auto it = servers_.begin(); it != servers_.end(); ++it) {
        if (it->get() == server) {
            servers_.erase(it);
            break;
        }
    }
    if (wasActive) {
        active_ = servers_.front().get();
        activateWindow(statusWindow(active_));
    }
    refreshTree();
    updateStatusBar();
}

void MainWindow::leaveWindow(ServerConnection* server, const QString& target) {
    if (server == nullptr || target.isEmpty()) {
        return;
    }
    // A channel we are on is parted — closing the window alone would sit in
    // the channel with nothing on screen to show for it — and the part
    // closes the window. Anything else, including a channel we have already
    // been thrown out of, just closes.
    const bool joined = server->session().network().channel(target.toStdString()) != nullptr;
    if (joined) {
        ServerConnection* previous = active_;
        active_ = server;
        cmdPart(target, QString());
        active_ = previous;
        return;
    }
    closeWindow(server, target);
}

void MainWindow::closeWindow(ServerConnection* server, const QString& target) {
    if (target.isEmpty()) {
        return;  // The status window is where unrouted output goes; never close it.
    }
    const QString mapKey = windowKey(server, target);
    if (QMdiSubWindow* sub = subWindows_.take(mapKey)) {
        removeSubWindow(sub);
    }
    if (ChatWindow* window = windows_.take(mapKey)) {
        window->deleteLater();
    }
    refreshTree();
}

void MainWindow::markActiveWindow(QMdiSubWindow* active) {
    // Which window the typing goes to, said quietly: a one-pixel line in the
    // theme's selection colour around the window in front. It matters most
    // when the windows are tiled, where several are visible at once and the
    // frame the style draws is easy to miss.
    const QWidget* front = active != nullptr ? active->widget() : nullptr;
    for (ChatWindow* window : windows_) {
        window->setFrontmost(window == front);
    }
    refreshTree();  // and its row in the server list
}

void MainWindow::removeSubWindow(QMdiSubWindow* sub) {
    // The window that takes over is chosen here, not left to QMdiArea: its
    // own choice follows the order windows were added in, so closing a
    // channel could put another network's status window in front, and what
    // it does with the maximised state depends on which window it thought
    // was active at the time — none, when the client is not focused. The
    // one used most recently before this one is what a person expects back.
    QMdiSubWindow* next = nullptr;
    if (sub == mdi_->currentSubWindow()) {
        const QList<QMdiSubWindow*> history =
            mdi_->subWindowList(QMdiArea::ActivationHistoryOrder);
        for (auto it = history.crbegin(); it != history.crend(); ++it) {
            if (*it != sub) {
                next = *it;
                break;
            }
        }
    }
    mdi_->removeSubWindow(sub);
    sub->deleteLater();
    if (next != nullptr) {
        mdi_->setActiveSubWindow(next);
    }
    settleWindows();
}

void MainWindow::settleWindows() {
    // Taking a window away can leave the others at the normal geometry they
    // have carried unused since they were made — a scatter of small frames
    // that reads as the area having been tiled. Unless the user tiled or
    // cascaded on purpose, the window in front is put back to full size; and
    // once more after the event loop has turned, because QMdiArea finishes
    // its own reshuffle of a removed window later than this call returns.
    const auto settle = [this]() {
        if (tiled_) {
            return;
        }
        if (QMdiSubWindow* front = mdi_->currentSubWindow()) {
            if (!front->isMaximized()) {
                front->showMaximized();
            }
        }
    };
    settle();
    QTimer::singleShot(0, this, settle);
}

void MainWindow::closeWindow(const QString& target) { closeWindow(active_, target); }

void MainWindow::activateWindow(ChatWindow* window) {
    if (window == nullptr) {
        return;
    }
    // A window's activation makes its network the active one — the network
    // input acts on and the toolbar reflects.
    if (window->server() != nullptr) {
        active_ = window->server();
    }
    const QString mapKey = windowKey(window->server(), window->target());
    if (QMdiSubWindow* sub = subWindows_.value(mapKey, nullptr)) {
        // Restore only from minimised. An unconditional showNormal() here
        // would un-maximise every window the moment it was activated, which
        // silently undid the maximised default.
        if (sub->isMinimized()) {
            sub->showNormal();
        }
        mdi_->setActiveSubWindow(sub);
        settleWindows();
    }
    window->clearActivity();
    window->focusInput();
    updateConnectAction();
    updateStatusBar();
    refreshTree();
}

ChatWindow* MainWindow::activeWindow() const {
    QMdiSubWindow* sub = mdi_->activeSubWindow();
    return sub != nullptr ? qobject_cast<ChatWindow*>(sub->widget()) : nullptr;
}

// --- output ---------------------------------------------------------------

namespace {

/// Which mark a line of this kind leaves on an unread window. Talk and events
/// are told apart because they are worth different attention: a channel where
/// someone is speaking is one to look at, a channel where someone joined
/// usually is not. What we say ourselves leaves no mark at all.
ChatWindow::Activity activityFor(LineKind kind, bool mention) {
    if (mention) {
        return ChatWindow::Activity::Highlight;
    }
    switch (kind) {
        case LineKind::Message:
        case LineKind::Action:
        case LineKind::Notice:
            return ChatWindow::Activity::Message;
        case LineKind::OwnMessage:
        case LineKind::Raw:
            return ChatWindow::Activity::None;
        default:
            return ChatWindow::Activity::Event;
    }
}

}  // namespace

QString MainWindow::prefixIn(ServerConnection* server, const QString& channel,
                             const QString& nick) const {
    if (server == nullptr || channel.isEmpty() || nick.isEmpty()) {
        return {};
    }
    const Channel* model = server->session().network().channel(channel.toStdString());
    if (model == nullptr) {
        return {};
    }
    const User* user = model->findUser(nick.toStdString(), server->session().network().caseMapping());
    if (user == nullptr) {
        return {};
    }
    const char highest = server->session().network().isupport().prefixes().highest(user->prefixes);
    return highest == '\0' ? QString() : QString(QChar::fromLatin1(highest));
}

void MainWindow::appendTo(ServerConnection* server, const QString& target, LineKind kind,
                          const QString& source, const QString& text_, const QString& prefixes,
                          bool detectLinks) {
    // A line in ones and zeros gets what it says after it, in parentheses and
    // in grey — the bits are still there to see, the meaning beside them.
    QString text = text_;
    const bool spoken = kind == LineKind::Message || kind == LineKind::OwnMessage ||
                        kind == LineKind::Action || kind == LineKind::Notice;
    if (spoken && QSettings().value(QStringLiteral("binary/translate"), true).toBool()) {
        const std::string decoded = fromBinary(formatted(text).text);
        if (!decoded.empty()) {
            text += QStringLiteral(" \x03" "14(%1)\x0f").arg(qs(decoded));
        }
    }

    ChatWindow* window = findWindow(server, target);
    if (window == nullptr) {
        // Anything with nowhere to go lands in the network's status window
        // rather than disappearing. A client that drops output is a client you
        // cannot debug from the inside.
        window = statusWindow(server);
    }

    ChatLine line;
    // Server-time when the current event carried one (bouncer playback, a
    // relayed line), otherwise now. nextLineTime_ is set for the duration of
    // one event in onEvent and cleared after, so command echoes stamp as now.
    line.timestamp = nextLineTime_.isValid() ? nextLineTime_ : QDateTime::currentDateTime();
    line.kind = kind;
    line.source = source;
    // What we say carries the same status prefix as what anyone else says.
    // The echo is built here rather than at each of the places that speak, so
    // /me, /say, a bare line and a script all get it alike.
    line.prefixes = (prefixes.isEmpty() &&
                     (kind == LineKind::OwnMessage || kind == LineKind::Action))
                        ? prefixIn(server, target, source)
                        : prefixes;
    line.detectLinks = detectLinks;
    line.body = formatted(text);
    // A line that arrived encrypted, or one of ours that went out encrypted —
    // which it did if this window has a key and the line was not "+p ".
    const bool ownLine = kind == LineKind::OwnMessage ||
                         (kind == LineKind::Action && server != nullptr &&
                          source == qs(server->session().network().myNick()));
    line.encrypted = nextLineEncrypted_;
#ifdef MIRACLE_HAVE_FISH
    line.encrypted = line.encrypted ||
                     (ownLine && server != nullptr && !target.isEmpty() &&
                      server->fish() != nullptr &&
                      server->fish()->key(target.toStdString()) != nullptr &&
                      !text.startsWith(QStringLiteral("+p "), Qt::CaseInsensitive));
#else
    Q_UNUSED(ownLine);
#endif
    // What someone else says, or does, to or about you. Our own lines never
    // count: saying your own name is not news.
    const bool mention = (kind == LineKind::Message || kind == LineKind::Action) &&
                         source != qs(server->session().network().myNick()) &&
                         isHighlight(server, qs(line.body.text));
    line.highlight = mention;
    const QDateTime when = line.timestamp;
    window->appendLine(std::move(line));

    logLine(server, target, when, kind, source, text);

    // Marked unless the user is looking at it: another window in front, or
    // the client not in front of anything. The second half is what makes the
    // mark on the window you left open mean something — and changeEvent
    // clears it the moment you come back to it.
    if (window != activeWindow() || !isActiveWindow()) {
        window->noteActivity(activityFor(kind, mention));
        // Counted for a query, whose row in the server list says how many
        // lines are waiting, since it is no longer opened in front.
        if (window->kind() == WindowKind::Query && spoken && kind != LineKind::OwnMessage) {
            window->noteUnreadLine();
        }
    }

    // A desktop notification when something worth looking up from another
    // window — or another application — has arrived: a mention, or any line in
    // a private query. Silent when the window is the one already in front and
    // the app has focus.
    const bool isQuery = window->kind() == WindowKind::Query && kind == LineKind::Message;
    const bool unseen = window != activeWindow() || !isActiveWindow();
    if ((mention || isQuery) && unseen && !source.isEmpty()) {
        const QString where = target.isEmpty() ? window->target() : target;
        notify(isQuery ? tr("%1 (private)").arg(source)
                       : tr("%1 in %2").arg(source, where),
               text);
    }
}
void MainWindow::appendTo(const QString& target, LineKind kind, const QString& source,
                          const QString& text, const QString& prefixes, bool detectLinks) {
    appendTo(active_, target, kind, source, text, prefixes, detectLinks);
}

void MainWindow::appendToAll(ServerConnection* server, const std::vector<std::string>& targets,
                             LineKind kind, const QString& source, const QString& text) {
    for (const std::string& target : targets) {
        appendTo(server, qs(target), kind, source, text);
    }
}

void MainWindow::refreshUsers(ServerConnection* server, const QString& channel) {
    ChatWindow* window = findWindow(server, channel);
    if (window == nullptr) {
        return;
    }
    const Channel* model = server->session().network().channel(channel.toStdString());
    if (model != nullptr) {
        window->setUsers(model->users(), server->session().network().isupport().prefixes());
    }
}
void MainWindow::refreshUsers(const QString& channel) { refreshUsers(active_, channel); }

void MainWindow::notify(const QString& title, const QString& body) {
    QSettings settings;
    if (!settings.value(QStringLiteral("notify/enabled"), true).toBool()) {
        return;
    }
    if (settings.value(QStringLiteral("notify/beep"), true).toBool()) {
        QApplication::beep();
    }
    if (!settings.value(QStringLiteral("notify/desktop"), true).toBool()) {
        return;
    }
    if (tray_ != nullptr && QSystemTrayIcon::supportsMessages()) {
        // The body is the display text; strip colour codes so the popup is
        // clean. 4s is long enough to read a line, short enough not to linger.
        QString text = qs(formatted(body).text);
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        // On Linux and the BSDs this becomes a desktop notification, whose
        // body the notification server reads as markup: left as it came, a
        // message could put a link with a false label, or an image fetched
        // from the sender's server, into the popup.
        text = text.toHtmlEscaped();
#endif
        tray_->showMessage(title, text, QSystemTrayIcon::Information, 4000);
    }
}

void MainWindow::logLine(ServerConnection* server, const QString& target, const QDateTime& when,
                         LineKind kind, const QString& source, const QString& text) {
    QSettings settings;
    if (!settings.value(QStringLiteral("logging/enabled"), false).toBool()) {
        return;
    }
    // Channels, private queries and the server's own chatter are three
    // different things to want kept: a channel log is a record of a room, a
    // query log is a conversation, and a status log is mostly diagnostics.
    // Each is its own switch, and all three are on once logging is.
    const ChatWindow* window = findWindow(server, target.isEmpty() ? kStatusKey : target);
    const WindowKind kind_of = window != nullptr ? window->kind() : WindowKind::Status;
    const char* key = kind_of == WindowKind::Channel  ? "logging/channels"
                      : kind_of == WindowKind::Query  ? "logging/queries"
                                                      : "logging/status";
    if (!settings.value(QString::fromLatin1(key), true).toBool()) {
        return;
    }

    // Logs sit beside the config, under logs/<network>/<window>.log. A file
    // name cannot carry a path separator or the other characters a target
    // might (a query nick is safe, but a channel is "#name"), so they are
    // folded to underscores.
    const auto sanitise = [](QString name) {
        if (name.isEmpty()) {
            return QStringLiteral("status");
        }
        name.replace(QRegularExpression(QStringLiteral("[^\\w.#+-]")), QStringLiteral("_"));
        // "." and ".." are directories, not names, and a leading dot hides
        // the file; none of them is what a log should be called.
        if (name.startsWith(QLatin1Char('.'))) {
            name.prepend(QLatin1Char('_'));
        }
        return name.left(120);
    };
    // The dialled host, which is stable for the whole connection, rather than
    // the display name, which starts as the host and becomes the network name
    // once known — using that would split one network's log across two folders.
    const QString network = server->host.isEmpty() ? server->displayName : server->host;
    const QDir base(QFileInfo(settings.fileName()).absolutePath());
    const QString dir = base.filePath(QStringLiteral("logs/%1").arg(sanitise(network)));
    // Logs hold private conversations, so they are the owner's alone: the
    // folders are closed to everyone else when they are made, and each file
    // when it is first written.
    const QString logsRoot = base.filePath(QStringLiteral("logs"));
    if (!QFileInfo::exists(dir)) {
        QDir().mkpath(dir);
        const auto ownerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        QFile::setPermissions(logsRoot, ownerOnly);
        QFile::setPermissions(dir, ownerOnly);
    }

    QFile file(QDir(dir).filePath(sanitise(target) + QStringLiteral(".log")));
    const bool fresh = !file.exists();
    if (!file.open(QIODevice::Append | QIODevice::Text)) {
        return;  // logging is best-effort; a failure never interrupts the chat
    }
    if (fresh) {
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    QString line = when.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss "));
    const bool speech = kind == LineKind::Message || kind == LineKind::OwnMessage;
    if (!source.isEmpty()) {
        line += speech ? QStringLiteral("<%1> ").arg(source) : QStringLiteral("%1 ").arg(source);
    }
    line += qs(formatted(text).text);  // colour codes stripped
    line += QLatin1Char('\n');
    file.write(line.toUtf8());
}

// --- events ---------------------------------------------------------------

void MainWindow::onEvent(ServerConnection* server, const Event& event) {
    using namespace miracle::ev;

    // Visited rather than tested with a chain of get_if, so that every branch
    // shares one binding and the compiler checks the alternatives are all
    // accounted for.
    std::visit(
        [this, server](const auto& e) {
            using T = std::decay_t<decltype(e)>;

            // For the duration of this event, lines are stamped with its
            // server-time when it has one; appendTo reads this. Cleared after
            // the visit so anything appended outside an event stamps as now.
            nextLineTime_ = eventTimeOf(e);
            if constexpr (requires { e.encrypted; }) {
                nextLineEncrypted_ = e.encrypted;
            } else {
                nextLineEncrypted_ = false;
            }
#ifdef MIRACLE_HAVE_FISH
            if constexpr (!std::is_same_v<T, RawIn> && !std::is_same_v<T, RawOut>) {
                ensureFishKeys(server);
            }
#endif

            if constexpr (std::is_same_v<T, Connecting>) {
                appendTo(server, kStatusKey, LineKind::Server, QString(),
                     tr("Connecting to %1:%2%3")
                         .arg(qs(e.host))
                         .arg(e.port)
                         .arg(e.tls ? tr(" (TLS)") : QString()));

            } else if constexpr (std::is_same_v<T, Connected>) {
                appendTo(server, kStatusKey, LineKind::Server, QString(), tr("Connected."));

            } else if constexpr (std::is_same_v<T, Registered>) {
                appendTo(server, kStatusKey, LineKind::Server, QString(),
                     tr("Registered as %1.").arg(qs(e.nick)));
                flushPendingJoins(server);
                if (!server->pendingJoins.isEmpty()) {
                    // Held back because the network has not said what it is
                    // called yet. ISUPPORT usually arrives a line later and
                    // releases them; this is the backstop for a server that
                    // never sends NETWORK= at all, where the check cannot be
                    // made and the joins should go ahead anyway.
                    QTimer::singleShot(5000, this, [this, server]() {
                        if (!ownsServer(server) || server->pendingJoins.isEmpty()) {
                            return;
                        }
                        server->expectedNetwork.clear();
                        flushPendingJoins(server);
                    });
                }
                // The server list's "perform": each line run as if typed in
                // this network's status window, after the joins. active_ is
                // pointed here for the duration so the commands land on the
                // right network.
                if (!server->perform.isEmpty()) {
                    ServerConnection* previous = active_;
                    active_ = server;
                    inPerform_ = true;
                    for (const QString& line : server->perform) {
                        if (!line.trimmed().isEmpty()) {
                            handleInput(QString(), line);
                        }
                    }
                    inPerform_ = false;
                    active_ = previous;
                }
                server->reconnectAttempts = 0;  // a clean registration resets the backoff
                scheduleSessionSave();
                updateStatusBar();
                refreshTree();
                fireScript(server, "CONNECT", scriptContext(server, kStatusKey));

            } else if constexpr (std::is_same_v<T, Disconnected>) {
                setOper(server, false);
                appendTo(server, kStatusKey, LineKind::Error, QString(),
                     tr("Disconnected: %1").arg(qs(e.reason)));
                updateStatusBar();
                refreshTree();
                // An unexpected drop dials back on its own; a wanted one stays
                // down (scheduleReconnect checks server->userQuit).
                scheduleReconnect(server);
                scheduleSessionSave();
                {
                    script::Context context = scriptContext(server, kStatusKey);
                    context.args = {e.reason};
                    fireScript(server, "DISCONNECT", context, qs(e.reason));
                }

            } else if constexpr (std::is_same_v<T, ChannelMessage>) {
                if (isIgnored(e.from) ||
                    floodCheck(server, e.from,
                               qs(e.channel))) {
                    return;
                }
                QString prefixes;
                if (const Channel* channel = server->session().network().channel(e.channel)) {
                    if (const User* user =
                            channel->findUser(e.from.nick, server->session().network().caseMapping())) {
                        const char highest =
                            server->session().network().isupport().prefixes().highest(user->prefixes);
                        if (highest != '\0') {
                            prefixes = QChar::fromLatin1(highest);
                        }
                    }
                }
                {
                    // Scripts see it first, and /haltdef keeps it off the screen.
                    script::Context context = scriptContext(server, qs(e.channel));
                    context.nick = e.from.nick;
                    context.address = e.from.user + "@" + e.from.host;
                    context.chan = e.channel;
                    const QString text = qs(e.text);
                    for (const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        context.args.push_back(word.toStdString());
                    }
                    if (fireScript(server, e.action ? "ACTION" : "TEXT", context, text)) {
                        return;
                    }
                }
                appendTo(server, qs(e.channel), e.action ? LineKind::Action : LineKind::Message,
                     qs(e.from.nick), qs(e.text), prefixes);
                if (!e.action) {
                    checkOperit(server, qs(e.channel), qs(e.from.nick), qs(e.text));
                }

            } else if constexpr (std::is_same_v<T, PrivateMessage>) {
                if (isIgnored(e.from) ||
                    floodCheck(server, e.from,
                               kStatusKey)) {
                    return;
                }
                // A private message with no window yet opens one — that is
                // what a query is, and burying it in the status window loses
                // conversations. Behind the window in front, unless asked
                // otherwise: the server list marks it, with a count.
                const QString from = qs(e.from.nick);
                {
                    script::Context context = scriptContext(server, from);
                    context.nick = e.from.nick;
                    context.address = e.from.user + "@" + e.from.host;
                    const QString text = qs(e.text);
                    for (const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        context.args.push_back(word.toStdString());
                    }
                    if (fireScript(server, e.action ? "ACTION" : "TEXT", context, text)) {
                        return;
                    }
                }
                if (findWindow(server, from) == nullptr) {
                    const bool raise =
                        QSettings().value(QStringLiteral("routing/raiseQueries"), false).toBool();
                    openWindow(server, from, WindowKind::Query, !raise);
                }
                appendTo(server, from, e.action ? LineKind::Action : LineKind::Message, from, qs(e.text));

            } else if constexpr (std::is_same_v<T, NoticeMessage>) {
                if (isIgnored(e.from) ||
                    floodCheck(server, e.from,
                               server->session().network().isChannel(e.target) ? qs(e.target) : kStatusKey)) {
                    return;
                }
                {
                    const bool inChannel = server->session().network().isChannel(e.target);
                    script::Context context =
                        scriptContext(server, inChannel ? qs(e.target) : qs(e.from.nick));
                    context.nick = e.from.nick;
                    context.address = e.from.user.empty() ? std::string() : e.from.user + "@" + e.from.host;
                    if (inChannel) {
                        context.chan = e.target;
                    }
                    const QString text = qs(e.text);
                    for (const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        context.args.push_back(word.toStdString());
                    }
                    if (fireScript(server, "NOTICE", context, text)) {
                        return;
                    }
                }
                // A channel notice in its channel. One to you from a person
                // in the window in front, where it will be read, unless that
                // is switched off; the server's own stay in the status window.
                if (server->session().network().isChannel(e.target)) {
                    appendTo(server, qs(e.target), LineKind::Notice, qs(e.from.nick), qs(e.text));
                } else if (!e.from.isServer() &&
                           QSettings().value(QStringLiteral("routing/noticesInFront"), true).toBool()) {
                    appendInFront(server, LineKind::Notice, qs(e.from.nick), qs(e.text));
                } else {
                    appendTo(server, kStatusKey, LineKind::Notice, qs(e.from.nick), qs(e.text));
                }

            } else if constexpr (std::is_same_v<T, CtcpRequest>) {
                if (isIgnored(e.from) ||
                    floodCheck(server, e.from,
                               server->session().network().isChannel(e.target) ? qs(e.target) : kStatusKey)) {
                    return;
                }
                if (e.command == "DCC") {
                    // A direct-transfer request: the DCC manager takes it, on
                    // this network. active_ is pointed here so its callbacks and
                    // status land on the right one.
                    active_ = server;
                    dccManager_->handleRequest(qs(e.from.nick), qs(e.args));
                    return;
                }
                // The session has already answered the ones it knows; this is
                // the record that it happened. In the window in front, so a
                // VERSION is seen; or, with that off, a channel CTCP in the
                // channel and a private one in the status window.
                const QString args = qs(e.args);
                const QString line =
                    tr("[ctcp] %1 requested %2%3")
                        .arg(qs(e.from.nick), qs(e.command),
                             args.isEmpty() ? QString() : QLatin1Char(' ') + args);
                if (QSettings().value(QStringLiteral("routing/ctcpInFront"), true).toBool()) {
                    appendInFront(server, LineKind::Server, QString(), line);
                } else {
                    appendTo(server,
                             server->session().network().isChannel(e.target) ? qs(e.target)
                                                                              : kStatusKey,
                             LineKind::Server, QString(), line);
                }

            } else if constexpr (std::is_same_v<T, CtcpReply>) {
                if (isIgnored(e.from)) {
                    return;
                }
                // The reply to a request we sent — in the window in front, or
                // with that off where a query with that person is open,
                // otherwise in the status window.
                const QString line = tr("[ctcp] %1 replied: %2 %3")
                                         .arg(qs(e.from.nick), qs(e.command), qs(e.args));
                if (QSettings().value(QStringLiteral("routing/ctcpInFront"), true).toBool()) {
                    appendInFront(server, LineKind::Server, QString(), line);
                } else {
                    appendTo(server,
                             findWindow(server, qs(e.from.nick)) != nullptr ? qs(e.from.nick)
                                                                             : kStatusKey,
                             LineKind::Server, QString(), line);
                }

            } else if constexpr (std::is_same_v<T, Joined>) {
                if (e.self) {
                    rememberChannel(server, qs(e.channel));
                    // Our own arrival: a datestamp is more use than our own
                    // nick and host, which we already know.
                    activateWindow(openWindow(server, qs(e.channel), WindowKind::Channel));
                    appendTo(server, qs(e.channel), LineKind::Join, QString(),
                         tr("Joined %1 at %2")
                             .arg(qs(e.channel),
                                  QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm"))));
                } else {
                    // Someone else: their nick is the news, and their
                    // user@host beside it unless that is switched off — it
                    // is what tells a regular from someone wearing their nick.
                    // Not hunted for links, since user@host is no address.
                    script::Context context = scriptContext(server, qs(e.channel));
                    context.nick = e.who.nick;
                    context.address = e.who.user + "@" + e.who.host;
                    context.chan = e.channel;
                    const bool scriptHalted = fireScript(server, "JOIN", context);
                    const bool showHost =
                        QSettings().value(QStringLiteral("display/joinHosts"), true).toBool() &&
                        !e.who.host.empty();
                    const QString who =
                        showHost ? tr("%1 (%2@%3)").arg(qs(e.who.nick), qs(e.who.user),
                                                         qs(e.who.host))
                                 : qs(e.who.nick);
                    if (!scriptHalted) {
                        appendTo(server, qs(e.channel), LineKind::Join, QString(),
                                 tr("%1 has joined %2").arg(who, qs(e.channel)), QString(),
                                 false);
                    }
                    applyAutoModes(server, qs(e.channel), e.who);
                }
                refreshUsers(server, qs(e.channel));

            } else if constexpr (std::is_same_v<T, Parted>) {
                if (e.self) {
                    forgetChannel(server, qs(e.channel));
                }
                if (e.self && findWindow(server, qs(e.channel)) == nullptr) {
                    // The echo of a part whose window is already closed —
                    // /part and the close marks do not wait for it. Nothing
                    // to say, and nowhere it belongs.
                    return;
                }
                bool partHalted = false;
                if (!e.self) {
                    script::Context context = scriptContext(server, qs(e.channel));
                    context.nick = e.who.nick;
                    context.address = e.who.user + "@" + e.who.host;
                    context.chan = e.channel;
                    for (const QString& word : qs(e.reason).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        context.args.push_back(word.toStdString());
                    }
                    partHalted = fireScript(server, "PART", context, qs(e.reason));
                }
                if (!partHalted) appendTo(server, qs(e.channel), LineKind::Part, QString(),
                     e.reason.empty()
                         ? tr("%1 has left %2").arg(qs(e.who.nick), qs(e.channel))
                         : tr("%1 has left %2 (%3)")
                               .arg(qs(e.who.nick), qs(e.channel), qs(e.reason)));
                if (e.self) {
                    closeWindow(server, qs(e.channel));
                } else {
                    refreshUsers(server, qs(e.channel));
                }

            } else if constexpr (std::is_same_v<T, Kicked>) {
                script::Context context = scriptContext(server, qs(e.channel));
                context.nick = e.by.nick;
                context.address = e.by.user.empty() ? std::string() : e.by.user + "@" + e.by.host;
                context.chan = e.channel;
                context.extra["knick"] = e.who;
                for (const QString& word : qs(e.reason).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    context.args.push_back(word.toStdString());
                }
                if (!fireScript(server, "KICK", context, qs(e.reason)))
                appendTo(server, qs(e.channel), LineKind::Kick, QString(),
                     tr("%1 was kicked by %2 (%3)")
                         .arg(qs(e.who), qs(e.by.nick), qs(e.reason)));
                if (e.self) {
                    forgetChannel(server, qs(e.channel));
                    closeWindow(server, qs(e.channel));
                } else {
                    refreshUsers(server, qs(e.channel));
                }

            } else if constexpr (std::is_same_v<T, Quit>) {
                script::Context context = scriptContext(server, kStatusKey);
                context.nick = e.who.nick;
                context.address = e.who.user + "@" + e.who.host;
                for (const QString& word : qs(e.reason).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                    context.args.push_back(word.toStdString());
                }
                if (!fireScript(server, "QUIT", context, qs(e.reason)))
                appendToAll(server, e.channels, LineKind::Quit, QString(),
                               e.reason.empty()
                                   ? tr("%1 has quit").arg(qs(e.who.nick))
                                   : tr("%1 has quit (%2)")
                                         .arg(qs(e.who.nick), qs(e.reason)));
                for (const std::string& channel : e.channels) {
                    refreshUsers(server, qs(channel));
                }

            } else if constexpr (std::is_same_v<T, NickChanged>) {
                script::Context context = scriptContext(server, kStatusKey);
                context.nick = e.from;
                context.address = e.who.user.empty() ? std::string() : e.who.user + "@" + e.who.host;
                context.extra["newnick"] = e.to;
                const bool nickHalted = fireScript(server, "NICK", context);
                const QString text =
                    e.self ? tr("You are now known as %1").arg(qs(e.to))
                           : tr("%1 is now known as %2").arg(qs(e.from), qs(e.to));
                for (const Channel& channel : server->session().network().channels()) {
                    if (channel.hasUser(e.to, server->session().network().caseMapping())) {
                        if (!nickHalted) {
                            appendTo(server, qs(channel.name()), LineKind::NickChange, QString(), text);
                        }
                        refreshUsers(server, qs(channel.name()));
                    }
                }
                if (e.self) {
                    updateStatusBar();
                }

            } else if constexpr (std::is_same_v<T, TopicChanged>) {
                if (ChatWindow* window = findWindow(server, qs(e.channel))) {
                    window->setTopic(qs(e.topic));
                }
                bool topicHalted = false;
                if (!e.who.empty()) {
                    script::Context context = scriptContext(server, qs(e.channel));
                    context.nick = e.who.nick;
                    context.address = e.who.user + "@" + e.who.host;
                    context.chan = e.channel;
                    for (const QString& word : qs(e.topic).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                        context.args.push_back(word.toStdString());
                    }
                    topicHalted = fireScript(server, "TOPIC", context, qs(e.topic));
                }
                if (!topicHalted)
                appendTo(server, qs(e.channel), LineKind::Topic, QString(),
                     e.who.empty() ? tr("Topic: %1").arg(qs(e.topic))
                                   : tr("%1 changed the topic to: %2")
                                         .arg(qs(e.who.nick), qs(e.topic)));

            } else if constexpr (std::is_same_v<T, ModesChanged>) {
                // Our own user modes: +o (or +O, a local operator on some
                // servers) is what being opered looks like from here.
                if (iequals(e.target, server->session().network().myNick(),
                            server->session().network().caseMapping())) {
                    bool adding = true;
                    for (const char c : e.modes) {
                        if (c == '+' || c == '-') {
                            adding = c == '+';
                        } else if (c == 'o' || c == 'O') {
                            setOper(server, adding);
                        }
                    }
                }
                QString args;
                for (const std::string& arg : e.args) {
                    args += QLatin1Char(' ') + qs(arg);
                }
                if (!fireModeScripts(server, e))
                appendTo(server, qs(e.target), LineKind::Mode, QString(),
                     tr("%1 sets mode %2%3")
                         .arg(e.who.empty() ? tr("server") : qs(e.who.nick), qs(e.modes),
                              args));
                refreshUsers(server, qs(e.target));
                // A ban or exception set or lifted while the channel's list
                // is open: fetch that list again, so the window follows. Our
                // own op being given or taken changes what it lets us do.
                if (const QPointer<BanListDialog> list =
                        banLists_.value(windowKey(server, qs(e.target)));
                    list != nullptr) {
                    for (const char mode : {'b', 'e'}) {
                        if (e.modes.find(mode) != std::string::npos) {
                            requestBanList(server, qs(e.target), mode);
                        }
                    }
                    const QString mine =
                        prefixIn(server, qs(e.target), qs(server->session().network().myNick()));
                    list->setCanEdit(!mine.isEmpty() && mine != QStringLiteral("+"));
                }

            } else if constexpr (std::is_same_v<T, NamesComplete>) {
                refreshUsers(server, qs(e.channel));

            } else if constexpr (std::is_same_v<T, Numeric>) {
                // raw handlers see every numeric. /haltdef keeps a plain one
                // out of the status window; replies with a window of their
                // own (whois, lists, bans) still go there.
                bool rawHalted = false;
                {
                    script::Context context = scriptContext(server, kStatusKey);
                    char code[8];
                    std::snprintf(code, sizeof code, "%03d", e.code);
                    context.extra["numeric"] = code;
                    context.args = e.params;
                    rawHalted = fireScript(server, "RAW", context, qs(e.text));
                }
                if (e.code == 381) {  // RPL_YOUREOPER
                    setOper(server, true);
                }
                if (e.code == 5) {
                    // ISUPPORT: the network's own name arrives here, which is
                    // what the restored joins were waiting to be checked
                    // against.
                    flushPendingJoins(server);
                }
                QStringList params;
                params.reserve(static_cast<qsizetype>(e.params.size()));
                for (const std::string& param : e.params) {
                    params.append(qs(param));
                }
                if (operitNumeric(server, e.code, params)) {
                    return;
                }
                if (banListNumeric(server, e.code, params)) {
                    return;
                }
                if (showWhoisNumeric(e.code, qs(e.text), params)) {
                    return;
                }
                if (showListNumeric(e.code, qs(e.text), params)) {
                    return;
                }
                if (rawHalted) {
                    return;
                }
                // Numerics with a dedicated event are already shown; the rest
                // land in the status window with the server's own wording,
                // which is often more useful than anything we would write.
                switch (e.code) {
                    case 1: case 5: case 332: case 353: case 366: case 433:
                        break;
                    default:
                        if (!e.text.empty()) {
                            appendTo(server, kStatusKey, LineKind::Server, QString(), qs(e.text));
                        }
                        break;
                }

            } else if constexpr (std::is_same_v<T, CapabilitiesChanged>) {
                // Worth showing: which capabilities are in force changes what
                // the server sends, so it changes what the client can be
                // expected to display.
                if (e.enabled.empty()) {
                    appendTo(server, kStatusKey, LineKind::Server, QString(),
                             tr("No capabilities in force."));
                } else {
                    QStringList names;
                    names.reserve(static_cast<qsizetype>(e.enabled.size()));
                    for (const std::string& name : e.enabled) {
                        names.append(qs(name));
                    }
                    appendTo(server, kStatusKey, LineKind::Server, QString(),
                             tr("Capabilities: %1").arg(names.join(QStringLiteral(", "))));
                }

            } else if constexpr (std::is_same_v<T, ServerError>) {
                appendTo(server, kStatusKey, LineKind::Error, QString(), qs(e.text));

            } else if constexpr (std::is_same_v<T, FishKeyExchanged>) {
#ifdef MIRACLE_HAVE_FISH
                storeFishKey(server, qs(e.nick), &e.key);
                const QString where = findWindow(server, qs(e.nick)) ? qs(e.nick) : kStatusKey;
                appendTo(server, where, LineKind::Server, QString(),
                         e.initiatedByUs
                             ? tr("FiSH: agreed a key with %1 (%2). What you say to them is encrypted.")
                                   .arg(qs(e.nick), e.key.cbc ? tr("CBC") : tr("ECB"))
                             : tr("FiSH: %1 started a key exchange; their key is now in use (%2). "
                                  "Any key you had for them was replaced.")
                                   .arg(qs(e.nick), e.key.cbc ? tr("CBC") : tr("ECB")));
#endif

            } else if constexpr (std::is_same_v<T, FishKeyExchangeFailed>) {
#ifdef MIRACLE_HAVE_FISH
                const QString where = findWindow(server, qs(e.nick)) ? qs(e.nick) : kStatusKey;
                appendTo(server, where, LineKind::Error, QString(),
                         tr("FiSH: key exchange with %1 failed — %2.").arg(qs(e.nick), qs(e.reason)));
#endif
            }
            // RawIn and RawOut are deliberately not displayed here; the
            // headless client is where the wire form belongs.
        },
        event);

    nextLineTime_ = QDateTime();  // back to "stamp as now" between events
    nextLineEncrypted_ = false;
}

// --- input ----------------------------------------------------------------

void MainWindow::handleInput(const QString& target, const QString& text) {
    if (text.isEmpty()) {
        return;
    }
    // on INPUT sees what was typed before anything is done with it, and can
    // /halt it. Only typed lines: what a script says does not come back here.
    if (!inPerform_) {
        script::Context context = scriptContext(active_, target);
        context.args.clear();
        for (const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            context.args.push_back(word.toStdString());
        }
        if (fireScript(active_, "INPUT", context, text)) {
            return;
        }
    }

    if (!text.startsWith(QLatin1Char('/'))) {
        if (target.isEmpty()) {
            appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
            return;
        }
        active_->session().privmsg(target.toStdString(), text.toStdString());
        appendTo(target, LineKind::OwnMessage, qs(active_->session().network().myNick()), text);
        return;
    }

    // "//command" runs a command with its $identifiers and %variables worked
    // out, as in mIRC. "//" before anything that is not a command escapes
    // the slash instead, for the rare line that starts with one.
    if (text.startsWith(QStringLiteral("//"))) {
        const int space = text.indexOf(QLatin1Char(' '));
        const QString name = text.mid(2, space < 0 ? -1 : space - 2).toLower();
        const QString rest = space < 0 ? QString() : text.mid(space + 1);
        if (!name.isEmpty() && scripts_) {
            const script::Context context = scriptContext(active_, target);
            if (scripts_->knowsCommand(name.toStdString())) {
                scripts_->runCommand(name.toStdString(), rest.toStdString(), context, true);
                scheduleScriptTimers();
                return;
            }
            const QString evaluated = qs(scripts_->evaluate(rest.toStdString(), context));
            if (runBuiltin(target, name, evaluated)) {
                return;
            }
        }
        const QString body = text.mid(1);
        active_->session().privmsg(target.toStdString(), body.toStdString());
        appendTo(target, LineKind::OwnMessage, qs(active_->session().network().myNick()), body);
        return;
    }

    const int space = text.indexOf(QLatin1Char(' '));
    const QString name = text.mid(1, space < 0 ? -1 : space - 1).toLower();
    const QString rest = space < 0 ? QString() : text.mid(space + 1);
    runCommand(target, name, rest);
}

const std::vector<MainWindow::CommandSpec>& MainWindow::commandTable() {
    // Ordered as a person would look for them, not alphabetically: joining and
    // talking first, then the channel-operator work, then the lookups, then the
    // things that end a session.
    static const std::vector<CommandSpec> table = {
        {"join j", "/join <#channel> [key]", "join a channel", &MainWindow::cmdJoin},
        {"part leave", "/part [#channel] [reason]", "leave a channel", &MainWindow::cmdPart},
        {"partall", "/partall [reason]", "leave every channel", &MainWindow::cmdPartAll},
        {"hop cycle", "/hop [#channel] [reason]", "part a channel and join it again",
         &MainWindow::cmdHop},

        {"msg m", "/msg <target> <text>", "send without opening a window",
         &MainWindow::cmdMsg},
        {"notice", "/notice <target> <text>", "send a notice", &MainWindow::cmdNotice},
        {"say", "/say <text>", "send to this window, slashes and all", &MainWindow::cmdSay},
        {"me", "/me <text>", "send an action to this window", &MainWindow::cmdMe},
        {"binary", "/binary <text>", "send to this window in ones and zeros",
         &MainWindow::cmdBinary},
        {"describe", "/describe <target> <text>", "send an action to a named target",
         &MainWindow::cmdDescribe},
        {"amsg", "/amsg <text>", "send to every channel you are on", &MainWindow::cmdAmsg},
        {"ame", "/ame <text>", "send an action to every channel you are on",
         &MainWindow::cmdAme},
        {"query", "/query <nick>", "open a private window", &MainWindow::cmdQuery},

        {"nick", "/nick <nick>", "change nickname", &MainWindow::cmdNick},
        {"away", "/away [reason]", "mark yourself away", &MainWindow::cmdAway},
        {"back", "/back", "come back from away", &MainWindow::cmdBack},

        {"topic", "/topic [#channel] [text]", "show a topic, or set it",
         &MainWindow::cmdTopic},
        {"names", "/names [#channel]", "list the users on a channel", &MainWindow::cmdNames},
        {"list", "/list [pattern]", "ask the server for its channel list",
         &MainWindow::cmdList},
        {"invite", "/invite <nick> [#channel]", "invite someone in", &MainWindow::cmdInvite},
        {"autoop aop", "/autoop [-r] [mask] [#channel]", "op whoever matches, on join",
         &MainWindow::cmdAutoOp},
        {"autovoice avoice", "/autovoice [-r] [mask] [#channel]",
         "voice whoever matches, on join", &MainWindow::cmdAutoVoice},
        {"ban b", "/ban [#channel] <nick|mask>", "ban a nick or mask from a channel",
         &MainWindow::cmdBan},
        {"unban", "/unban [#channel] <nick|mask>", "lift a ban",
         &MainWindow::cmdUnban},
        {"kickban kb", "/kickban [#channel] <nick> [reason]", "ban then kick",
         &MainWindow::cmdKickban},
        {"kick k", "/kick [#channel] <nick> [reason]", "remove someone from a channel",
         &MainWindow::cmdKick},
        {"mode", "/mode [target] <modes> [args]", "set modes", &MainWindow::cmdMode},
        {"op", "/op [#channel] <nick...>", "give operator status", &MainWindow::cmdOp},
        {"deop", "/deop [#channel] <nick...>", "take operator status", &MainWindow::cmdDeop},
        {"voice", "/voice [#channel] <nick...>", "give voice", &MainWindow::cmdVoice},
        {"devoice", "/devoice [#channel] <nick...>", "take voice", &MainWindow::cmdDevoice},

        {"whois w", "/whois <nick>", "look a user up", &MainWindow::cmdWhois},
        {"whowas", "/whowas <nick>", "look up someone who has left", &MainWindow::cmdWhowas},
        {"ctcp", "/ctcp <target> <request> [args]", "send a CTCP request",
         &MainWindow::cmdCtcp},
        {"ping", "/ping <nick>", "time a CTCP round trip", &MainWindow::cmdPing},
        {"links", "/links [[server] mask]", "list the servers linked to the network",
         &MainWindow::cmdLinks},

        {"server connect", "/server [-m] <host>[:port] [port] [-plain] [-insecure]",
         "connect; -m opens a new network, -plain drops TLS, -insecure trusts the "
         "certificate unasked",
         &MainWindow::cmdServer},
        {"clear", "/clear", "empty this window's scrollback", &MainWindow::cmdClear},
        {"close", "/close", "close this window", &MainWindow::cmdClose},
        {"ignore", "/ignore [nick|mask]", "hide someone, or list who is hidden",
         &MainWindow::cmdIgnore},
        {"unignore", "/unignore <nick|mask>", "stop ignoring someone",
         &MainWindow::cmdUnignore},
        {"dcc", "/dcc send <nick> [file]", "send a file directly to someone",
         &MainWindow::cmdDcc},
        {"alias", "/alias <name> <commands>", "define a command; $1, $2-, $me, $nick, $chan",
         &MainWindow::cmdAlias},
        {"unalias", "/unalias <name>", "remove an alias", &MainWindow::cmdUnalias},
        {"on", "/on TEXT <match> <command>", "run a command when a message matches",
         &MainWindow::cmdOn},
        {"scripts", "/scripts", "list the loaded scripts, their aliases and events",
         &MainWindow::cmdScripts},
        {"load", "/load [-rs] <file>", "load a script from the scripts folder or a path",
         &MainWindow::cmdLoad},
        {"unload", "/unload [-rs] <file>", "unload a script", &MainWindow::cmdUnload},
        {"reload", "/reload [file]", "read scripts again from disk", &MainWindow::cmdReload},
        {"scriptedit sedit", "/scriptedit [file]", "open the script editor (Alt+R)",
         &MainWindow::cmdScriptEditor},
        {"module modules", "/module [load|unload <name>]",
         "list the modules, or switch one on or off", &MainWindow::cmdModule},
#ifdef MIRACLE_HAVE_FISH
        {"setkey", "/setkey [#channel|nick] <[cbc:|ecb:]key>",
         "encrypt with FiSH (Blowfish) here; bare lists who has a key", &MainWindow::cmdSetKey},
        {"delkey", "/delkey [#channel|nick]", "stop encrypting with FiSH", &MainWindow::cmdDelKey},
        {"showkey", "/showkey [#channel|nick]", "show the FiSH key, to you only",
         &MainWindow::cmdShowKey},
        {"keyx", "/keyx [-ecb] [nick]", "agree on a FiSH key with someone (DH1080)",
         &MainWindow::cmdKeyx},
#endif
        {"help", "/help [command]", "list the commands, or explain one",
         &MainWindow::cmdHelp},
        {"raw quote", "/raw <line>", "send a protocol line as typed", &MainWindow::cmdRaw},
        {"disconnect", "/disconnect", "drop the connection without quitting",
         &MainWindow::cmdDisconnect},
        {"quit exit", "/quit [reason]", "disconnect and close the client",
         &MainWindow::cmdQuit},
    };
    return table;
}

namespace {

/// Splits "one two three" into its first word and the rest, with no empty
/// middle: callers care about "was there a word" and "what came after".
std::pair<QString, QString> firstWord(const QString& text) {
    const QString trimmed = text.trimmed();
    const int space = trimmed.indexOf(QLatin1Char(' '));
    if (space < 0) {
        return {trimmed, QString()};
    }
    return {trimmed.left(space), trimmed.mid(space + 1).trimmed()};
}

}  // namespace

bool MainWindow::runBuiltin(const QString& target, const QString& name, const QString& rest) {
    for (const CommandSpec& spec : commandTable()) {
        for (const QString& alias :
             QString::fromLatin1(spec.names).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (alias == name) {
                (this->*spec.run)(target, rest);
                return true;
            }
        }
    }
    return runOperCommand(target, name, rest);
}

void MainWindow::runCommand(const QString& target, const QString& name, const QString& rest) {
    // A script's alias shadows nothing built in: the table is tried first, so
    // /msg cannot be redefined, and only an otherwise-unknown name falls
    // through to the script engine — its own commands (/echo, /set,
    // /timer, …) and then the aliases.
    if (runBuiltin(target, name, rest)) {
        return;
    }
    if (scripts_ && scripts_->runCommand(name.toStdString(), rest.toStdString(),
                                         scriptContext(active_, target))) {
        scheduleScriptTimers();
        return;
    }
    appendTo(target, LineKind::Error, QString(), tr("Unknown command: /%1").arg(name));
}

const std::vector<MainWindow::OperSpec>& MainWindow::operTable() {
    // Tried after the client's own table, so where a name is taken there —
    // /connect dials, /close closes a window — the server's command goes by
    // another: /sconnect, /closeunreg.
    // The commands an IRC operator has on ratbox and its heirs (charybdis,
    // solanum), UnrealIRCd and InspIRCd. Which of them a server knows, and
    // who may use them, is the server's business: one it lacks answers
    // 421, one you may not use answers 481, and both land in the status
    // window like any other reply.
    using F = OperForm;
    static const std::vector<OperSpec> table = {
        {"oper", "OPER", "/oper <name> <password>", "become an IRC operator", F::Oper, 2,
         nullptr},
        {"kill", "KILL", "/kill <nick> [reason]", "disconnect someone from the network",
         F::Trailing, 1, "Killed"},

        {"kline", "KLINE", "/kline [time] <user@host> [time] [ON server] <reason>",
         "ban a mask from this server", F::Line, 1, nullptr},
        {"unkline", "UNKLINE", "/unkline <user@host> [ON server]", "lift a K-line", F::Pass,
         1, nullptr},
        {"gline", "GLINE", "/gline <user@host> [time] <reason>",
         "ban a mask from the whole network", F::Line, 1, nullptr},
        {"ungline", "UNGLINE", "/ungline <user@host>", "lift a G-line", F::Pass, 1, nullptr},
        {"dline", "DLINE", "/dline [time] <ip[/cidr]> [ON server] <reason>",
         "refuse connections from an address", F::Line, 1, nullptr},
        {"undline", "UNDLINE", "/undline <ip> [ON server]", "lift a D-line", F::Pass, 1,
         nullptr},
        {"zline", "ZLINE", "/zline <*@ip> [time] <reason>",
         "refuse an address before it registers", F::Line, 1, nullptr},
        {"gzline", "GZLINE", "/gzline <*@ip> [time] <reason>", "a Z-line for the network",
         F::Line, 1, nullptr},
        {"xline", "XLINE", "/xline [time] <realname> [ON server] <reason>",
         "ban by real name", F::Line, 1, nullptr},
        {"unxline", "UNXLINE", "/unxline <realname> [ON server]", "lift an X-line", F::Pass,
         1, nullptr},
        {"resv", "RESV", "/resv [time] <#channel|nick> [ON server] <reason>",
         "reserve a channel or nick", F::Line, 1, nullptr},
        {"unresv", "UNRESV", "/unresv <#channel|nick> [ON server]", "lift a reservation",
         F::Pass, 1, nullptr},
        {"shun", "SHUN", "/shun <user@host> [time] <reason>",
         "keep someone connected but unable to act", F::Line, 1, nullptr},
        {"eline", "ELINE", "/eline <user@host> [types] [time] [reason]",
         "exempt a mask from bans, as the server spells it", F::Pass, 1, nullptr},
        {"adminkline", "ADMINKLINE", "/adminkline <user@host> <reason>",
         "a K-line only an admin can lift", F::Line, 1, nullptr},
        {"admindline", "ADMINDLINE", "/admindline <ip> <reason>",
         "a D-line only an admin can lift", F::Line, 1, nullptr},
        {"adminresv", "ADMINRESV", "/adminresv <#channel|nick> <reason>",
         "a reservation only an admin can lift", F::Line, 1, nullptr},
        {"gungline", "GUNGLINE", "/gungline <user@host> <reason>",
         "vote to lift a G-line (three opers, three servers)", F::Trailing, 1, nullptr},
        {"unreject", "UNREJECT", "/unreject <ip>", "take an address out of the reject cache",
         F::Pass, 1, nullptr},
        {"testgecos", "TESTGECOS", "/testgecos <realname>",
         "show which X-line a real name meets", F::Trailing, 0, nullptr},
        {"testline", "TESTLINE", "/testline <[nick!]user@host|ip>",
         "show which ban or auth block a mask meets", F::Pass, 1, nullptr},
        {"testmask", "TESTMASK", "/testmask <[nick!]user@host> [:realname]",
         "count the users a mask matches", F::Pass, 1, nullptr},

        {"wallops", "WALLOPS", "/wallops <text>", "message everyone with +w", F::Trailing,
         0, nullptr},
        {"operwall", "OPERWALL", "/operwall <text>", "message the other operators",
         F::Trailing, 0, nullptr},
        {"globops", "GLOBOPS", "/globops <text>", "message the operators network-wide",
         F::Trailing, 0, nullptr},
        {"adminwall", "ADMINWALL", "/adminwall <text>", "message the server admins (+a)",
         F::Trailing, 0, nullptr},
        {"locops", "LOCOPS", "/locops <text>", "message this server's operators",
         F::Trailing, 0, nullptr},

        {"sajoin", "SAJOIN", "/sajoin <nick> <#channel>", "put someone in a channel",
         F::Pass, 2, nullptr},
        {"sapart", "SAPART", "/sapart <nick> <#channel> [reason]",
         "take someone out of a channel", F::Trailing, 2, nullptr},
        {"sanick", "SANICK", "/sanick <nick> <newnick>", "change someone's nick", F::Pass, 2,
         nullptr},
        {"samode", "SAMODE", "/samode <#channel> <modes> [args]",
         "set modes without holding op", F::Pass, 2, nullptr},
        {"saquit", "SAQUIT", "/saquit <nick> <reason>", "make someone quit", F::Trailing, 1,
         nullptr},
        {"chghost", "CHGHOST", "/chghost <nick> <host>", "change someone's host", F::Pass, 2,
         nullptr},
        {"chgident", "CHGIDENT", "/chgident <nick> <ident>", "change someone's ident",
         F::Pass, 2, nullptr},
        {"chgname", "CHGNAME", "/chgname <nick> <realname>", "change someone's real name",
         F::Trailing, 1, nullptr},

        {"stats", "STATS", "/stats <letter> [server]", "ask a server for its tables",
         F::Pass, 1, nullptr},
        {"trace", "TRACE", "/trace [server|nick]", "follow the path to a server or user",
         F::Pass, 0, nullptr},
        {"chantrace", "CHANTRACE", "/chantrace <#channel>",
         "trace everyone in a channel, with their server", F::Pass, 1, nullptr},
        {"masktrace", "MASKTRACE", "/masktrace <[nick!]user@host> [realname]",
         "trace the users a mask matches", F::Trailing, 1, nullptr},
        {"etrace", "ETRACE", "/etrace [-full|-v4|-v6|nick]",
         "list local users with their addresses", F::Pass, 0, nullptr},
        {"rehash", "REHASH", "/rehash [option]", "make the server reread its config",
         F::Pass, 0, nullptr},
        {"sconnect", "CONNECT", "/sconnect <server> [port] [remote]",
         "link a server (CONNECT; /connect dials one)", F::Pass, 1, nullptr},
        {"squit", "SQUIT", "/squit <server> [reason]", "unlink a server", F::Trailing, 1,
         nullptr},
        {"set", "SET", "/set <option> <value>", "change a server setting at runtime",
         F::Pass, 1, nullptr},
        {"closeunreg", "CLOSE", "/closeunreg", "drop connections still registering (CLOSE)",
         F::Pass, 0, nullptr},
        {"tempshun", "TEMPSHUN", "/tempshun [-]<nick> [reason]",
         "shun someone until they disconnect; -nick lifts it", F::Trailing, 1, nullptr},
        {"spamfilter", "SPAMFILTER", "/spamfilter [add|del] <type> <targets> <action> ...",
         "list or change the spam filters, as the server spells it", F::Pass, 0, nullptr},
        {"rmtkl", "RMTKL", "/rmtkl <mask> <types> [-skipperm] [-silent]",
         "remove every ban that matches a mask", F::Pass, 0, nullptr},
        {"dccdeny", "DCCDENY", "/dccdeny <filemask> <reason>", "refuse DCC of a file name",
         F::Trailing, 1, nullptr},
        {"undccdeny", "UNDCCDENY", "/undccdeny <filemask>", "lift a DCC refusal", F::Pass, 1,
         nullptr},
        {"jumpserver", "JUMPSERVER", "/jumpserver <server[:port]> <NEW|ALL> <reason>",
         "send users to another server", F::Trailing, 2, nullptr},

        {"sethost", "SETHOST", "/sethost <host>", "change your own host", F::Pass, 1,
         nullptr},
        {"setident", "SETIDENT", "/setident <ident>", "change your own ident", F::Pass, 1,
         nullptr},
        {"opermotd", "OPERMOTD", "/opermotd", "show the operators' message of the day",
         F::Pass, 0, nullptr},
        {"addmotd", "ADDMOTD", "/addmotd <text>", "add a line to the MOTD", F::Trailing, 0,
         nullptr},
        {"addomotd", "ADDOMOTD", "/addomotd <text>", "add a line to the operators' MOTD",
         F::Trailing, 0, nullptr},
        {"sdesc", "SDESC", "/sdesc <description>", "change this server's description",
         F::Trailing, 0, nullptr},
        {"modlist", "MODLIST", "/modlist [match]", "list the server's modules (ratbox)",
         F::Pass, 0, nullptr},
        {"modload", "MODLOAD", "/modload <[path/]module.so>", "load a module into the server",
         F::Pass, 1, nullptr},
        {"modunload", "MODUNLOAD", "/modunload <module.so>", "unload a module from the server",
         F::Pass, 1, nullptr},
        {"modrestart", "MODRESTART", "/modrestart", "reload every module in the server",
         F::Pass, 0, nullptr},
        {"uhelp", "UHELP", "/uhelp [topic]", "the server's help as a user sees it",
         F::Pass, 0, nullptr},
        {"smodule", "MODULE", "/smodule [server]",
         "list the server's loaded modules (MODULE; /module is the client's)",
         F::Pass, 0, nullptr},
        {"mkpasswd", "MKPASSWD", "/mkpasswd <method> <password>",
         "hash a password for the server's config", F::Oper, 2, nullptr},
        {"tsctl", "TSCTL", "/tsctl <time|alltime|offset ...>",
         "show or adjust the server clock", F::Pass, 1, nullptr},
        {"dns", "DNS", "/dns [l|i]", "the server's resolver statistics", F::Pass, 0, nullptr},

        {"die", "DIE", "/die [server.name]", "shut the server down", F::Confirm, 0, nullptr},
        {"restart", "RESTART", "/restart [server.name]", "restart the server", F::Confirm, 0,
         nullptr},
    };
    return table;
}

const std::vector<MainWindow::OperSpec>& MainWindow::queryTable() {
    // Questions any user may put to a server. Sent as typed, and the answer
    // comes back to the status window; a server that does not know one says
    // so with 421.
    using F = OperForm;
    static const std::vector<OperSpec> table = {
        {"motd", "MOTD", "/motd [server]", "the message of the day", F::Pass, 0, nullptr},
        {"lusers", "LUSERS", "/lusers", "how many users, servers and operators", F::Pass, 0,
         nullptr},
        {"version", "VERSION", "/version [server]", "the server's software and version",
         F::Pass, 0, nullptr},
        {"admin", "ADMIN", "/admin [server]", "who runs the server", F::Pass, 0, nullptr},
        {"info", "INFO", "/info [server]", "about the server software", F::Pass, 0, nullptr},
        {"time", "TIME", "/time [server]", "the server's clock", F::Pass, 0, nullptr},
        {"map", "MAP", "/map", "the network's servers as a tree", F::Pass, 0, nullptr},
        {"rules", "RULES", "/rules", "the server's rules", F::Pass, 0, nullptr},
        {"credits", "CREDITS", "/credits", "who wrote the server", F::Pass, 0, nullptr},
        {"license", "LICENSE", "/license", "the server's licence", F::Pass, 0, nullptr},
        {"botmotd", "BOTMOTD", "/botmotd", "the message of the day for bots", F::Pass, 0,
         nullptr},
        {"helpop", "HELPOP", "/helpop [topic]", "the server's own help", F::Pass, 0, nullptr},
        {"who", "WHO", "/who [mask] [flags]", "find users by mask", F::Pass, 0, nullptr},
        {"userhost", "USERHOST", "/userhost <nick...>", "the user@host of up to five nicks",
         F::Pass, 1, nullptr},
        {"userip", "USERIP", "/userip <nick...>", "the address of up to five nicks", F::Pass,
         1, nullptr},
        {"ison", "ISON", "/ison <nick...>", "which of these nicks are online", F::Pass, 1,
         nullptr},
        {"knock", "KNOCK", "/knock <#channel> [reason]", "ask an invite-only channel in",
         F::Trailing, 1, nullptr},
        {"users", "USERS", "/users [server]", "local and global user counts", F::Pass, 0,
         nullptr},
        {"accept", "ACCEPT", "/accept <nick|-nick|*>",
         "who may message you while you are +g (caller ID)", F::Pass, 1, nullptr},
        {"monitor", "MONITOR", "/monitor <+|-> <nick[,nick]>|C|L|S",
         "be told when nicks come and go", F::Pass, 1, nullptr},
        {"cnotice", "CNOTICE", "/cnotice <nick> <#channel> <text>",
         "a notice past the flood limits, as a channel op", F::Trailing, 2, nullptr},
        {"cprivmsg", "CPRIVMSG", "/cprivmsg <nick> <#channel> <text>",
         "a message past the flood limits, as a channel op", F::Trailing, 2, nullptr},
        {"silence", "SILENCE", "/silence [+|-mask]", "refuse messages from a mask at the server",
         F::Pass, 0, nullptr},
        {"setname", "SETNAME", "/setname <real name>", "change your real name", F::Trailing,
         0, nullptr},
    };
    return table;
}

bool MainWindow::runOperCommand(const QString& target, const QString& name,
                                const QString& rest) {
    const auto named = [&name](const OperSpec& spec) {
        return QString::fromLatin1(spec.names)
            .split(QLatin1Char(' '), Qt::SkipEmptyParts)
            .contains(name);
    };
    auto found = std::find_if(operTable().begin(), operTable().end(), named);
    bool query = false;
    if (found == operTable().end()) {
        found = std::find_if(queryTable().begin(), queryTable().end(), named);
        if (found == queryTable().end()) {
            return false;
        }
        query = true;
    }
    const OperSpec& spec = *found;
    const std::string verb = spec.verb;
    const QString where = target.isEmpty() ? kStatusKey : target;

    // Words before the trailing part, then the trailing part itself.
    std::vector<std::string> params;
    QString trailing;
    QString remaining = rest.trimmed();
    const auto take = [&remaining]() {
        const auto [head, tail] = firstWord(remaining);
        remaining = tail;
        return head;
    };

    switch (spec.form) {
        case OperForm::Pass:
        case OperForm::Confirm:
        case OperForm::Oper:
            while (!remaining.isEmpty()) {
                if (remaining.startsWith(QLatin1Char(':'))) {
                    trailing = remaining.mid(1);  // typed as a trailing part
                    break;
                }
                params.push_back(take().toStdString());
            }
            break;
        case OperForm::Trailing:
            for (int i = 0; i < spec.lead && !remaining.isEmpty(); ++i) {
                params.push_back(take().toStdString());
            }
            trailing = remaining.startsWith(QLatin1Char(':')) ? remaining.mid(1) : remaining;
            break;
        case OperForm::Line: {
            // A duration is digits, with or without units: 60, 0, 1d, 2h30m.
            static const QRegularExpression duration(
                QStringLiteral("^\\d+([smhdwy]\\d*)*$"),
                QRegularExpression::CaseInsensitiveOption);
            const auto nextIs = [&remaining](const QRegularExpression& re) {
                return re.match(firstWord(remaining).first).hasMatch();
            };
            bool timed = false;
            if (nextIs(duration) && !firstWord(remaining).second.isEmpty()) {
                params.push_back(take().toStdString());  // ratbox: time first
                timed = true;
            }
            if (!remaining.isEmpty()) {
                params.push_back(take().toStdString());  // the mask
            }
            if (!timed && !remaining.isEmpty() && nextIs(duration)) {
                params.push_back(take().toStdString());  // Unreal: time after
            }
            if (firstWord(remaining).first.compare(QLatin1String("ON"), Qt::CaseInsensitive) ==
                    0 &&
                !firstWord(remaining).second.isEmpty()) {
                params.push_back(take().toStdString());
                params.push_back(take().toStdString());
            }
            trailing = remaining.startsWith(QLatin1Char(':')) ? remaining.mid(1) : remaining;
            break;
        }
    }

    const bool needsText =
        spec.form == OperForm::Trailing && spec.lead == 0 && spec.fallback == nullptr;
    if (static_cast<int>(params.size()) < spec.lead || (needsText && trailing.isEmpty())) {
        usageError(target, name);
        return true;
    }
    if (trailing.isEmpty() && spec.fallback != nullptr) {
        trailing = QString::fromLatin1(spec.fallback);
    }

    if (spec.form == OperForm::Confirm) {
        const QString server = params.empty() ? tr("the server you are on")
                                              : qs(params.front());
        const auto answer = QMessageBox::question(
            this, tr("/%1").arg(name),
            tr("Send %1 to %2? Everyone on it will be disconnected.")
                .arg(qs(verb), server),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return true;
        }
    }

    // What went out, so a ban whose words were taken apart can be checked —
    // except a password, which is not put on the screen or in a log.
    QString shown = qs(verb);
    for (std::size_t i = 0; i < params.size(); ++i) {
        const bool secret = spec.form == OperForm::Oper && i == 1;
        shown += QLatin1Char(' ') + (secret ? QStringLiteral("********") : qs(params[i]));
    }
    if (!trailing.isEmpty()) {
        params.push_back(trailing.toStdString());
        shown += QStringLiteral(" :") + trailing;
    }
    active_->session().sendCommand(verb, std::move(params), !trailing.isEmpty());
    // A question needs no echo, its answer is the record; an operator's act
    // gets one, so what went out can be checked.
    if (!query) {
        appendTo(where, LineKind::Server, QString(), tr("[oper] %1").arg(shown), QString(),
                 false);
    }
    return true;
}

void MainWindow::setOper(ServerConnection* server, bool oper) {
    if (server->oper == oper) {
        return;
    }
    server->oper = oper;
    for (ChatWindow* window : windows_) {
        if (window->server() == server) {
            window->setOper(oper);
        }
    }
}

void MainWindow::usageError(const QString& target, const QString& name) {
    // Matched on whole aliases, not on a prefix: "whois w" starts with "who",
    // and a prefix match would answer /whowas with the wrong usage line.
    for (const CommandSpec& spec : commandTable()) {
        const QStringList aliases =
            QString::fromLatin1(spec.names).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (aliases.contains(name)) {
            appendTo(target, LineKind::Error, QString(),
                     tr("Usage: %1").arg(QString::fromLatin1(spec.usage)));
            return;
        }
    }
    for (const auto* table : {&operTable(), &queryTable()}) {
        for (const OperSpec& spec : *table) {
            if (QString::fromLatin1(spec.names).split(QLatin1Char(' ')).contains(name)) {
                appendTo(target, LineKind::Error, QString(),
                         tr("Usage: %1").arg(QString::fromLatin1(spec.usage)));
                return;
            }
        }
    }
    appendTo(target, LineKind::Error, QString(), tr("Bad arguments to /%1").arg(name));
}

QString MainWindow::channelFor(const QString& target, QString& rest, const QString& name) {
    const auto [head, tail] = firstWord(rest);
    if (!head.isEmpty() && active_->session().network().isChannel(head.toStdString())) {
        rest = tail;
        return head;
    }
    if (!target.isEmpty() && active_->session().network().isChannel(target.toStdString())) {
        return target;
    }
    appendTo(target, LineKind::Error, QString(),
             tr("/%1 needs a channel — name one, or run it in a channel window").arg(name));
    return {};
}

// --- joining and leaving ---------------------------------------------------

void MainWindow::cmdJoin(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("join"));
        return;
    }
    // "#a,#b key1,key2" is one JOIN on the wire, so the split is only into
    // channels and keys, never into separate commands.
    const auto [channels, key] = firstWord(rest);
    active_->session().join(channels.toStdString(), key.toStdString());
}

void MainWindow::cmdPart(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("part"));
    if (channel.isEmpty()) {
        return;
    }
    active_->session().part(channel.toStdString(), remainder.toStdString());

    // The window goes now, not when the server's PART comes back: sometimes
    // it never does. A bouncer answers a PART for a channel it is not in
    // itself — one it could not join, or on a network it is not connected to
    // — by forgetting the channel without a word to the client, and the
    // window then sat there looking as though the close mark did nothing.
    // Forgotten here as well, so it is not rejoined next session; the echo,
    // when it does arrive, finds nothing left to do.
    active_->session().network().removeChannel(channel.toStdString());
    forgetChannel(active_, channel);
    closeWindow(active_, channel);
    refreshTree();
}

void MainWindow::cmdPartAll(const QString& target, const QString& rest) {
    const auto& channels = active_->session().network().channels();
    if (channels.empty()) {
        appendTo(target, LineKind::Error, QString(), tr("You are not on any channel."));
        return;
    }
    // Copied first: parting mutates the very list being walked.
    std::vector<std::string> names;
    names.reserve(channels.size());
    for (const Channel& channel : channels) {
        names.push_back(channel.name());
    }
    for (const std::string& channel : names) {
        active_->session().part(channel, rest.toStdString());
    }
}

void MainWindow::cmdHop(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("hop"));
    if (channel.isEmpty()) {
        return;
    }
    active_->session().part(channel.toStdString(), remainder.toStdString());
    active_->session().join(channel.toStdString());
}

// --- talking ---------------------------------------------------------------

void MainWindow::cmdMsg(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("msg"));
        return;
    }
    active_->session().privmsg(to.toStdString(), body.toStdString());
    if (findWindow(to) == nullptr && !active_->session().network().isChannel(to.toStdString())) {
        openWindow(to, WindowKind::Query);
    }
    appendTo(to, LineKind::OwnMessage, qs(active_->session().network().myNick()), body);
}

void MainWindow::cmdNotice(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("notice"));
        return;
    }
    active_->session().notice(to.toStdString(), body.toStdString());
    // Where it was typed, when there is no window of its own to go to.
    const bool here = findWindow(to) == nullptr &&
                      QSettings().value(QStringLiteral("routing/noticesInFront"), true).toBool();
    appendTo(here ? target : to, LineKind::Notice, qs(active_->session().network().myNick()),
             body);
}

void MainWindow::cmdSay(const QString& target, const QString& rest) {
    if (target.isEmpty()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
        return;
    }
    active_->session().privmsg(target.toStdString(), rest.toStdString());
    appendTo(target, LineKind::OwnMessage, qs(active_->session().network().myNick()), rest);
}

void MainWindow::cmdMe(const QString& target, const QString& rest) {
    if (target.isEmpty()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
        return;
    }
    active_->session().action(target.toStdString(), rest.toStdString());
    appendTo(target, LineKind::Action, qs(active_->session().network().myNick()), rest);
}

void MainWindow::cmdBinary(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("binary"));
        return;
    }
    if (target.isEmpty()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
        return;
    }
    // Nine bytes on the wire for each one of text, so a line holds about
    // fifty. Longer text goes as several lines, cut between characters so
    // that each line reads back on its own.
    constexpr qsizetype kBytesPerLine = 40;
    const QString nick = qs(active_->session().network().myNick());
    QString chunk;
    const auto flush = [&]() {
        if (chunk.isEmpty()) {
            return;
        }
        const std::string bits = toBinary(chunk.toStdString());
        active_->session().privmsg(target.toStdString(), bits);
        appendTo(target, LineKind::OwnMessage, nick, qs(bits));
        chunk.clear();
    };
    for (qsizetype i = 0; i < rest.size(); ++i) {
        // A surrogate pair is one character; it is not split.
        const qsizetype width =
            rest.at(i).isHighSurrogate() && i + 1 < rest.size() ? 2 : 1;
        const QString character = rest.mid(i, width);
        if (chunk.toUtf8().size() + character.toUtf8().size() > kBytesPerLine) {
            flush();
        }
        chunk += character;
        i += width - 1;
    }
    flush();
}

void MainWindow::cmdDescribe(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("describe"));
        return;
    }
    active_->session().action(to.toStdString(), body.toStdString());
    appendTo(to, LineKind::Action, qs(active_->session().network().myNick()), body);
}

void MainWindow::cmdAmsg(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("amsg"));
        return;
    }
    if (active_->session().network().channels().empty()) {
        appendTo(target, LineKind::Error, QString(), tr("You are not on any channel."));
        return;
    }
    for (const Channel& channel : active_->session().network().channels()) {
        active_->session().privmsg(channel.name(), rest.toStdString());
        appendTo(qs(channel.name()), LineKind::OwnMessage, qs(active_->session().network().myNick()),
                 rest);
    }
}

void MainWindow::cmdAme(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("ame"));
        return;
    }
    if (active_->session().network().channels().empty()) {
        appendTo(target, LineKind::Error, QString(), tr("You are not on any channel."));
        return;
    }
    for (const Channel& channel : active_->session().network().channels()) {
        active_->session().action(channel.name(), rest.toStdString());
        appendTo(qs(channel.name()), LineKind::Action, qs(active_->session().network().myNick()), rest);
    }
}

void MainWindow::cmdQuery(const QString& target, const QString& rest) {
    const auto [nick, body] = firstWord(rest);
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("query"));
        return;
    }
    activateWindow(openWindow(nick, WindowKind::Query));
    if (!body.isEmpty()) {
        active_->session().privmsg(nick.toStdString(), body.toStdString());
        appendTo(nick, LineKind::OwnMessage, qs(active_->session().network().myNick()), body);
    }
}

// --- who you are -----------------------------------------------------------

void MainWindow::cmdNick(const QString& target, const QString& rest) {
    const QString nick = rest.trimmed();
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("nick"));
        return;
    }
    active_->session().sendCommand("NICK", {nick.toStdString()});
}

void MainWindow::cmdAway(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    // An AWAY with no reason is how the protocol spells "back", which is why
    // /back below is the same command with nothing in it.
    if (rest.trimmed().isEmpty()) {
        active_->session().sendCommand("AWAY", {});
    } else {
        active_->session().sendCommand("AWAY", {rest.toStdString()}, true);
    }
}

void MainWindow::cmdBack(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    Q_UNUSED(rest);
    active_->session().sendCommand("AWAY", {});
}

// --- channels --------------------------------------------------------------

void MainWindow::cmdTopic(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("topic"));
    if (channel.isEmpty()) {
        return;
    }
    if (remainder.isEmpty()) {
        active_->session().sendCommand("TOPIC", {channel.toStdString()});
    } else {
        active_->session().sendCommand("TOPIC", {channel.toStdString(), remainder.toStdString()}, true);
    }
}

void MainWindow::cmdNames(const QString& target, const QString& rest) {
    const QString channel = rest.trimmed().isEmpty() ? target : rest.trimmed();
    if (channel.isEmpty()) {
        usageError(target, QStringLiteral("names"));
        return;
    }
    active_->session().sendCommand("NAMES", {channel.toStdString()});
}

void MainWindow::cmdList(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    if (rest.trimmed().isEmpty()) {
        active_->session().sendCommand("LIST", {});
        return;
    }
    active_->session().sendCommand("LIST", {rest.trimmed().toStdString()});
}

void MainWindow::cmdInvite(const QString& target, const QString& rest) {
    auto [nick, remainder] = firstWord(rest);
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("invite"));
        return;
    }
    const QString channel = channelFor(target, remainder, QStringLiteral("invite"));
    if (channel.isEmpty()) {
        return;
    }
    active_->session().sendCommand("INVITE", {nick.toStdString(), channel.toStdString()});
}


void MainWindow::cmdAutoOp(const QString& target, const QString& rest) {
    editAutoRules(target, rest, 'o');
}

void MainWindow::cmdAutoVoice(const QString& target, const QString& rest) {
    editAutoRules(target, rest, 'v');
}

void MainWindow::editAutoRules(const QString& target, const QString& rest, char mode) {
    const QString what = mode == 'o' ? tr("Auto-op") : tr("Auto-voice");
    QString remainder = rest.trimmed();

    // Bare: show what is standing, for this mode only — the two lists are
    // asked about separately and reading both at once helps nobody.
    if (remainder.isEmpty()) {
        bool any = false;
        for (const AutoRule& rule : autoRules_) {
            if (rule.mode != mode) {
                continue;
            }
            if (!any) {
                appendTo(target, LineKind::Server, QString(), tr("%1:").arg(what));
                any = true;
            }
            appendTo(target, LineKind::Server, QString(),
                     rule.channel == QStringLiteral("*")
                         ? QStringLiteral("  %1").arg(rule.mask)
                         : QStringLiteral("  %1  on %2").arg(rule.mask, rule.channel));
        }
        if (!any) {
            appendTo(target, LineKind::Server, QString(), tr("%1 list is empty.").arg(what));
        }
        return;
    }

    bool removing = false;
    if (remainder.startsWith(QStringLiteral("-r")) ) {
        removing = true;
        remainder = remainder.mid(2).trimmed();
    }

    auto [maskWord, channelWord] = firstWord(remainder);
    if (maskWord.isEmpty()) {
        usageError(target, mode == 'o' ? QStringLiteral("autoop") : QStringLiteral("autovoice"));
        return;
    }

    AutoRule rule;
    rule.mode = mode;
    rule.mask = normalizeMask(maskWord);
    // No channel given means this window's, when it is a channel, and
    // everywhere when it is not — typing /autoop in a channel almost always
    // means that channel.
    const QString scope = channelWord.trimmed();
    if (!scope.isEmpty()) {
        rule.channel = scope;
    } else if (!target.isEmpty() &&
               active_->session().network().isChannel(target.toStdString())) {
        rule.channel = target;
    }

    if (removing) {
        const qsizetype had = autoRules_.size();
        autoRules_.removeAll(rule);
        if (autoRules_.size() == had) {
            appendTo(target, LineKind::Error, QString(),
                     tr("No %1 rule for %2 on %3.")
                         .arg(what.toLower(), rule.mask, rule.channel));
            return;
        }
        AutoRule::save(autoRules_);
        appendTo(target, LineKind::Server, QString(),
                 tr("%1 off for %2 on %3.").arg(what, rule.mask, rule.channel));
        return;
    }

    if (!autoRules_.contains(rule)) {
        autoRules_.append(rule);
        AutoRule::save(autoRules_);
    }
    appendTo(target, LineKind::Server, QString(),
             tr("%1 for %2 on %3.").arg(what, rule.mask, rule.channel));
}

void MainWindow::cmdBan(const QString& target, const QString& rest) {
    setBan(target, rest, true);
}

void MainWindow::cmdUnban(const QString& target, const QString& rest) {
    setBan(target, rest, false);
}

void MainWindow::setBan(const QString& target, const QString& rest, bool on) {
    QString remainder = rest;
    const QString channel =
        channelFor(target, remainder, on ? QStringLiteral("ban") : QStringLiteral("unban"));
    if (channel.isEmpty()) {
        return;
    }
    const auto [who, ignored] = firstWord(remainder);
    static_cast<void>(ignored);
    if (who.isEmpty()) {
        usageError(target, on ? QStringLiteral("ban") : QStringLiteral("unban"));
        return;
    }
    active_->session().sendCommand(
        "MODE", {channel.toStdString(), on ? "+b" : "-b", normalizeMask(who).toStdString()});
}

void MainWindow::cmdKickban(const QString& target, const QString& rest) {
    // Ban first, then kick: the other way round leaves a gap in which they
    // can come straight back, which is the whole reason for doing both.
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("kickban"));
    if (channel.isEmpty()) {
        return;
    }
    const auto [nick, reason] = firstWord(remainder);
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("kickban"));
        return;
    }
    const QString scoped = channel + QLatin1Char(' ') + nick;
    cmdBan(target, scoped);
    cmdKick(target, reason.isEmpty() ? scoped : scoped + QLatin1Char(' ') + reason);
}

void MainWindow::cmdKick(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("kick"));
    if (channel.isEmpty()) {
        return;
    }
    const auto [nick, reason] = firstWord(remainder);
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("kick"));
        return;
    }
    if (reason.isEmpty()) {
        active_->session().sendCommand("KICK", {channel.toStdString(), nick.toStdString()});
    } else {
        active_->session().sendCommand("KICK",
                             {channel.toStdString(), nick.toStdString(), reason.toStdString()},
                             true);
    }
}

void MainWindow::cmdMode(const QString& target, const QString& rest) {
    QString remainder = rest.trimmed();
    if (remainder.isEmpty()) {
        // Bare /mode in a channel window asks what the modes are, which is the
        // question a bare /mode is usually meant to be.
        if (!target.isEmpty() && active_->session().network().isChannel(target.toStdString())) {
            active_->session().sendCommand("MODE", {target.toStdString()});
            return;
        }
        usageError(target, QStringLiteral("mode"));
        return;
    }

    std::vector<std::string> params;
    const auto [head, tail] = firstWord(remainder);
    // A first word that is neither a channel nor a mode string is a nick, and
    // MODE takes it as the target either way; only a leading +/- means the
    // target was left out and this window is it.
    if (head.startsWith(QLatin1Char('+')) || head.startsWith(QLatin1Char('-'))) {
        if (target.isEmpty()) {
            usageError(target, QStringLiteral("mode"));
            return;
        }
        params.push_back(target.toStdString());
        remainder = rest.trimmed();
    } else {
        params.push_back(head.toStdString());
        remainder = tail;
    }
    for (const QString& word :
         remainder.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        params.push_back(word.toStdString());
    }
    active_->session().sendCommand("MODE", params);
}

void MainWindow::applyPrefixMode(const QString& target, const QString& rest,
                                 const QString& name, char mode, bool add) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, name);
    if (channel.isEmpty()) {
        return;
    }
    const QStringList nicks = remainder.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (nicks.isEmpty()) {
        usageError(target, name);
        return;
    }

    // MODES says how many mode changes the server will take in one line. Going
    // over it gets the tail silently dropped, so the list is sent in batches.
    const int batch = std::max(1, active_->session().network().isupport().number("MODES", 3));
    for (int start = 0; start < nicks.size(); start += batch) {
        const QStringList slice = nicks.mid(start, batch);
        std::vector<std::string> params;
        params.push_back(channel.toStdString());
        params.push_back((add ? "+" : "-") + std::string(slice.size(), mode));
        for (const QString& nick : slice) {
            params.push_back(nick.toStdString());
        }
        active_->session().sendCommand("MODE", params);
    }
}

void MainWindow::cmdOp(const QString& target, const QString& rest) {
    applyPrefixMode(target, rest, QStringLiteral("op"), 'o', true);
}

void MainWindow::cmdDeop(const QString& target, const QString& rest) {
    applyPrefixMode(target, rest, QStringLiteral("deop"), 'o', false);
}

void MainWindow::cmdVoice(const QString& target, const QString& rest) {
    applyPrefixMode(target, rest, QStringLiteral("voice"), 'v', true);
}

void MainWindow::cmdDevoice(const QString& target, const QString& rest) {
    applyPrefixMode(target, rest, QStringLiteral("devoice"), 'v', false);
}

// --- looking things up -----------------------------------------------------

void MainWindow::cmdWhois(const QString& target, const QString& rest) {
    runWhois(target, rest);
}

void MainWindow::cmdLinks(const QString& /*target*/, const QString& rest) {
    // Bare, or a mask, or a server to ask and a mask: the words go through as
    // they are, and the replies are laid out by showListNumeric.
    std::vector<std::string> params;
    for (const QString& word : rest.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        params.push_back(word.toStdString());
    }
    active_->session().sendCommand("LINKS", std::move(params));
}

void MainWindow::cmdWhowas(const QString& target, const QString& rest) {
    const QString nick = rest.trimmed();
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("whowas"));
        return;
    }
    active_->session().sendCommand("WHOWAS", {nick.toStdString()});
}

void MainWindow::cmdCtcp(const QString& target, const QString& rest) {
    const auto [to, remainder] = firstWord(rest);
    const auto [request, args] = firstWord(remainder);
    if (to.isEmpty() || request.isEmpty()) {
        usageError(target, QStringLiteral("ctcp"));
        return;
    }
    QString body = request.toUpper();
    if (!args.isEmpty()) {
        body += QLatin1Char(' ') + args;
    }
    active_->session().privmsg(to.toStdString(), "\x01" + body.toStdString() + "\x01");
    appendTo(target, LineKind::Server, QString(),
             tr("[ctcp] %1 to %2").arg(body, to));
}

void MainWindow::cmdPing(const QString& target, const QString& rest) {
    const QString nick = rest.trimmed();
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("ping"));
        return;
    }
    // Seconds, because that is what the reply is compared against by every
    // other client that will ever answer this.
    const QString stamp = QString::number(QDateTime::currentSecsSinceEpoch());
    active_->session().privmsg(nick.toStdString(), "\x01PING " + stamp.toStdString() + "\x01");
    appendTo(target, LineKind::Server, QString(), tr("[ctcp] PING to %1").arg(nick));
}

// --- windows and the session ----------------------------------------------

void MainWindow::cmdClear(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    if (ChatWindow* window = findWindow(target)) {
        window->chatView()->clear();
    }
}

void MainWindow::cmdClose(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    closeWindow(target);
}

char MainWindow::heldMode(ServerConnection* server, const QString& channel,
                         const QString& nick) const {
    const QString prefix = prefixIn(server, channel, nick);
    if (prefix.isEmpty()) {
        return '\0';
    }
    return server->session().network().isupport().prefixes().modeForPrefix(
        prefix.at(0).toLatin1());
}

void MainWindow::applyAutoModes(ServerConnection* server, const QString& channel,
                                const Prefix& who) {
    if (autoRules_.isEmpty() || server == nullptr) {
        return;
    }
    const QString me = qs(server->session().network().myNick());
    if (me.isEmpty() || who.nick == me.toStdString()) {
        return;  // never act on ourselves
    }

    // What we may hand out is bounded by what we hold: an op can give either,
    // a halfop only voice on the networks that have one, and anyone else
    // nothing at all. Trying anyway would only earn a "You're not channel
    // operator" for every join.
    const char mine = heldMode(server, channel, me);
    const bool canOp = mine == 'q' || mine == 'a' || mine == 'o';
    const bool canVoice = canOp || mine == 'h';
    if (!canVoice) {
        return;
    }

    const QString target = qs(who.nick);
    const QString hostmask = qs(who.str());  // nick!user@host
    char wanted = '\0';
    for (const AutoRule& rule : autoRules_) {
        if (!globMatch(rule.channel, channel) || !globMatch(rule.mask, hostmask)) {
            continue;
        }
        // Op outranks voice when both match, rather than the last rule read
        // winning by accident.
        if (rule.mode == 'o' && canOp) {
            wanted = 'o';
            break;
        }
        if (rule.mode == 'v' && wanted == '\0') {
            wanted = 'v';
        }
    }
    if (wanted == '\0') {
        return;
    }

    // Nothing to do if they already hold it, or better — a channel owner
    // does not want to be handed a voice.
    const char already = heldMode(server, channel, target);
    if (already == 'q' || already == 'a' || already == 'o' ||
        (wanted == 'v' && (already == 'h' || already == 'v'))) {
        return;
    }

    server->session().sendCommand(
        "MODE", {channel.toStdString(), std::string("+") + wanted, target.toStdString()});
}

void MainWindow::checkOperit(ServerConnection* server, const QString& channel,
                             const QString& nick, const QString& text) {
    QSettings settings;
    if (!settings.value(QStringLiteral("operit/enabled"), false).toBool()) {
        return;
    }
    QString word = settings.value(QStringLiteral("operit/word")).toString().trimmed();
    if (word.isEmpty()) {
        word = QStringLiteral("operit");
    }
    if (qs(formatted(text).text).trimmed().compare(word, Qt::CaseInsensitive) != 0) {
        return;
    }
    const QStringList allowed =
        settings.value(QStringLiteral("operit/channels"))
            .toString()
            .split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
    const bool here = std::any_of(allowed.begin(), allowed.end(), [&](const QString& glob) {
        return globMatch(glob, channel);
    });
    if (!here) {
        return;
    }

    // Nothing to ask about if we could not give it, or they already have it.
    const char mine = heldMode(server, channel, qs(server->session().network().myNick()));
    if (mine != 'q' && mine != 'a' && mine != 'o') {
        return;
    }
    const char theirs = heldMode(server, channel, nick);
    if (theirs == 'q' || theirs == 'a' || theirs == 'o') {
        return;
    }

    const CaseMapping mapping = server->session().network().caseMapping();
    for (ServerConnection::OperitAsk& ask : server->operitAsks) {
        if (iequals(ask.nick.toStdString(), nick.toStdString(), mapping)) {
            if (!ask.channels.contains(channel, Qt::CaseInsensitive)) {
                ask.channels.append(channel);
            }
            return;  // the WHOIS is already out
        }
    }
    server->operitAsks.append({nick, {channel}, false});
    server->session().sendCommand("WHOIS", {nick.toStdString()});
}

bool MainWindow::operitNumeric(ServerConnection* server, int code, const QStringList& params) {
    if (server->operitAsks.isEmpty()) {
        return false;
    }
    // Every WHOIS reply names its subject straight after our own nick.
    const QString nick = params.value(1);
    const CaseMapping mapping = server->session().network().caseMapping();
    const auto ask = std::find_if(server->operitAsks.begin(), server->operitAsks.end(),
                                  [&](const ServerConnection::OperitAsk& candidate) {
                                      return iequals(candidate.nick.toStdString(),
                                                     nick.toStdString(), mapping);
                                  });
    if (ask == server->operitAsks.end()) {
        return false;
    }
    // A WHOIS the user asked for about the same person is still shown.
    const bool alsoTheirs = whoisOutstanding_ &&
                            iequals(whoisTarget_.toStdString(), nick.toStdString(), mapping);

    switch (code) {
        case 313:  // RPL_WHOISOPERATOR
            ask->isOper = true;
            return !alsoTheirs;
        case 318:    // RPL_ENDOFWHOIS
        case 401: {  // ERR_NOSUCHNICK — gone before the answer came
            const ServerConnection::OperitAsk done = *ask;
            server->operitAsks.erase(ask);
            for (const QString& channel : done.channels) {
                if (!done.isOper) {
                    appendTo(server, channel, LineKind::Server, QString(),
                             tr("[operit] %1 asked for op, but is not an IRC operator")
                                 .arg(done.nick));
                    continue;
                }
                // Checked again: a lot can change in the time a WHOIS takes.
                const char mine =
                    heldMode(server, channel, qs(server->session().network().myNick()));
                const char theirs = heldMode(server, channel, done.nick);
                if ((mine == 'q' || mine == 'a' || mine == 'o') && theirs != 'q' &&
                    theirs != 'a' && theirs != 'o') {
                    server->session().sendCommand(
                        "MODE", {channel.toStdString(), "+o", done.nick.toStdString()});
                }
            }
            return !alsoTheirs;
        }
        default:
            // The rest of the WHOIS — who they are, where, how idle — is only
            // in the way of the one line wanted from it.
            return !alsoTheirs && ((code >= 300 && code < 400) || code == 275 ||
                                   code == 276 || code == 671);
    }
}

void MainWindow::loadHighlights() {
    QSettings settings;
    highlightOwnNick_ = settings.value(QStringLiteral("highlight/ownNick"), true).toBool();
    highlightWords_ = settings.value(QStringLiteral("highlight/words")).toStringList();
}

bool MainWindow::isHighlight(ServerConnection* server, const QString& text) const {
    QStringList words = highlightWords_;
    if (highlightOwnNick_ && server != nullptr) {
        const QString me = qs(server->session().network().myNick());
        if (!me.isEmpty()) {
            words.prepend(me);
        }
    }
    // Whole words: a nick of "jon" is not mentioned by "jonas", and a word
    // is not found inside a longer one. The edges are checked against word
    // characters only, so "Jonaz:" and "@Jonaz" both still count.
    for (const QString& word : words) {
        if (word.isEmpty()) {
            continue;
        }
        const QRegularExpression pattern(
            QStringLiteral("(?<!\\w)%1(?!\\w)").arg(QRegularExpression::escape(word)),
            QRegularExpression::CaseInsensitiveOption);
        if (pattern.match(text).hasMatch()) {
            return true;
        }
    }
    return false;
}

bool MainWindow::isIgnored(const Prefix& from) const {
    if (ignoreMasks_.isEmpty() && floodIgnores_.isEmpty()) {
        return false;
    }
    const QString who = qs(from.str());  // nick!user@host
    for (const QString& mask : ignoreMasks_) {
        if (globMatch(mask, who)) {
            return true;
        }
    }
    const QDateTime now = QDateTime::currentDateTime();
    for (auto it = floodIgnores_.cbegin(); it != floodIgnores_.cend(); ++it) {
        if (it.value() > now && globMatch(it.key(), who)) {
            return true;
        }
    }
    return false;
}

bool MainWindow::floodCheck(ServerConnection* server, const Prefix& from, const QString& where) {
    QSettings settings;
    if (!settings.value(QStringLiteral("flood/enabled"), true).toBool() || from.isServer() ||
        from.host.empty()) {
        return false;
    }
    // Never ourselves: through a bouncer what another of our clients says
    // comes back as a line from us, and so does an ASCII file we play.
    if (from.nick == server->session().network().myNick()) {
        return false;
    }
    const int lines = std::max(2, settings.value(QStringLiteral("flood/lines"), 8).toInt());
    const int seconds = std::max(1, settings.value(QStringLiteral("flood/seconds"), 4).toInt());
    const int minutes = std::max(1, settings.value(QStringLiteral("flood/minutes"), 60).toInt());

    // Counted by the time the line was said, not when it arrived: a bouncer
    // replaying its buffer on connect delivers an hour of someone in a burst,
    // and server-time keeps that from looking like a flood.
    const qint64 now = (nextLineTime_.isValid() ? nextLineTime_ : QDateTime::currentDateTime())
                           .toMSecsSinceEpoch();
    const qint64 windowStart = now - static_cast<qint64>(seconds) * 1000;

    // By host, so changing nick in the middle does not start the count over.
    const QString host = qs(from.host).toLower();
    QList<qint64>& seen = floodSeen_[host];
    while (!seen.isEmpty() && seen.constFirst() <= windowStart) {
        seen.removeFirst();
    }
    seen.append(now);

    // Keep the table from growing without end on a busy network.
    if (floodSeen_.size() > 4096) {
        for (auto it = floodSeen_.begin(); it != floodSeen_.end();) {
            it = (it.value().isEmpty() || it.value().constLast() <= windowStart)
                     ? floodSeen_.erase(it)
                     : std::next(it);
        }
    }
    const QDateTime wall = QDateTime::currentDateTime();
    for (auto it = floodIgnores_.begin(); it != floodIgnores_.end();) {
        it = it.value() <= wall ? floodIgnores_.erase(it) : std::next(it);
    }

    if (seen.size() <= lines) {
        return false;
    }
    const int counted = static_cast<int>(seen.size());
    floodSeen_.remove(host);
    const QString mask = QStringLiteral("*!*@") + qs(from.host);
    floodIgnores_.insert(mask, wall.addSecs(static_cast<qint64>(minutes) * 60));
    appendTo(server, where, LineKind::Error, QString(),
             tr("Flood from %1: %2 lines in %3 s. Ignoring %4 for %5 minutes "
                "(/unignore %4 lifts it).")
                 .arg(qs(from.nick))
                 .arg(counted)
                 .arg(seconds)
                 .arg(mask)
                 .arg(minutes));
    return true;
}

void MainWindow::cmdIgnore(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        // Bare /ignore lists what is on it.
        const QDateTime now = QDateTime::currentDateTime();
        QStringList flooded;
        for (auto it = floodIgnores_.cbegin(); it != floodIgnores_.cend(); ++it) {
            if (it.value() > now) {
                flooded.append(tr("  %1 (flood, %2 min left)")
                                   .arg(it.key())
                                   .arg((now.secsTo(it.value()) + 59) / 60));
            }
        }
        if (ignoreMasks_.isEmpty() && flooded.isEmpty()) {
            appendTo(target, LineKind::Server, QString(), tr("Ignore list is empty."));
            return;
        }
        appendTo(target, LineKind::Server, QString(), tr("Ignoring:"));
        for (const QString& mask : ignoreMasks_) {
            appendTo(target, LineKind::Server, QString(), QStringLiteral("  %1").arg(mask));
        }
        for (const QString& line : std::as_const(flooded)) {
            appendTo(target, LineKind::Server, QString(), line);
        }
        return;
    }
    const QString mask = normalizeMask(rest);
    if (!ignoreMasks_.contains(mask)) {
        ignoreMasks_.append(mask);
        QSettings().setValue(QStringLiteral("ignore/masks"), ignoreMasks_);
    }
    appendTo(target, LineKind::Server, QString(), tr("Now ignoring %1.").arg(mask));
}


#ifdef MIRACLE_HAVE_FISH
// --- FiSH -----------------------------------------------------------------

QString MainWindow::fishNetworkId(ServerConnection* server) {
    const QString name = qs(std::string(server->session().network().name()));
    return name.isEmpty() ? server->host : name;
}

void MainWindow::ensureFishKeys(ServerConnection* server) {
    if (server == nullptr) {
        return;
    }
    const QString id = fishNetworkId(server);
    if (id.isEmpty() || id == server->fishLoadedFor) {
        return;
    }
    FishModule* fishModule = server->fish();
    if (fishModule == nullptr) {
        return;
    }
    server->fishLoadedFor = id;
    std::vector<std::string> held;
    for (const auto& [folded, entry] : fishModule->keys()) {
        held.push_back(entry.target);
    }
    for (const std::string& target : held) {
        fishModule->removeKey(target);
    }
    const QChar sep(0x1f);
    for (const QString& entry : QSettings().value(QStringLiteral("fish/keys")).toStringList()) {
        const QStringList parts = entry.split(sep);
        if (parts.size() != 3 || parts[0] != id) {
            continue;
        }
        if (const auto key = fish::parseKey(parts[2].toStdString())) {
            fishModule->setKey(parts[1].toStdString(), *key);
        }
    }
}

void MainWindow::storeFishKey(ServerConnection* server, const QString& target,
                              const fish::Key* key) {
    const QString id = fishNetworkId(server);
    const QChar sep(0x1f);
    QSettings settings;
    QStringList entries = settings.value(QStringLiteral("fish/keys")).toStringList();
    const QString folded = qs(fold(target.toStdString(), server->session().network().caseMapping()));
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&](const QString& entry) {
                                     const QStringList parts = entry.split(sep);
                                     return parts.size() == 3 && parts[0] == id &&
                                            qs(fold(parts[1].toStdString(),
                                                    server->session().network().caseMapping())) ==
                                                folded;
                                 }),
                  entries.end());
    if (key != nullptr) {
        entries.append(id + sep + target + sep + qs(key->typed()));
    }
    settings.setValue(QStringLiteral("fish/keys"), entries);
}

FishModule* MainWindow::fishHere(const QString& target) {
    if (active_ == nullptr) {
        return nullptr;
    }
    if (active_->fish() == nullptr) {
        appendTo(target, LineKind::Error, QString(),
                 tr("FiSH is not switched on. /module load fish, or Settings → Modules."));
        return nullptr;
    }
    ensureFishKeys(active_);
    return active_->fish();
}

void MainWindow::cmdSetKey(const QString& target, const QString& rest) {
    FishModule* fishModule = fishHere(target);
    if (fishModule == nullptr) {
        return;
    }
    const QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);

    if (words.isEmpty()) {
        // Bare: who has a key on this network. Never the keys themselves.
        if (fishModule->keys().empty()) {
            appendTo(target, LineKind::Server, QString(), tr("No FiSH keys on this network."));
            return;
        }
        QStringList names;
        for (const auto& [folded, entry] : fishModule->keys()) {
            names << QStringLiteral("%1 (%2)").arg(qs(entry.target),
                                                    entry.key.cbc ? tr("CBC") : tr("ECB"));
        }
        appendTo(target, LineKind::Server, QString(), tr("FiSH keys: %1").arg(names.join(QStringLiteral(", "))));
        return;
    }

    QString where = target;
    QString typed = words.first();
    if (words.size() >= 2) {
        where = words.at(0);
        typed = words.mid(1).join(QLatin1Char(' '));
    }
    if (where.isEmpty()) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Which channel or nick? /setkey #channel <key>, or use it in that window."));
        return;
    }
    const auto key = fish::parseKey(typed.toStdString());
    if (!key) {
        usageError(target, QStringLiteral("setkey"));
        return;
    }
    fishModule->setKey(where.toStdString(), *key);
    storeFishKey(active_, where, &*key);
    appendTo(target, LineKind::Server, QString(),
             tr("FiSH: what you say in %1 is now encrypted (%2). Lines from there in FiSH are "
                "decrypted with the same key.")
                 .arg(where, key->cbc ? tr("CBC") : tr("ECB")));
    if (!key->cbc) {
        appendTo(target, LineKind::Server, QString(),
                 tr("ECB repeats itself: the same line always encrypts the same way. Use it only "
                    "with clients that cannot do CBC."));
    }
}

void MainWindow::cmdDelKey(const QString& target, const QString& rest) {
    FishModule* fishModule = fishHere(target);
    if (fishModule == nullptr) {
        return;
    }
    const QString where = rest.trimmed().isEmpty() ? target : rest.trimmed();
    if (where.isEmpty()) {
        usageError(target, QStringLiteral("delkey"));
        return;
    }
    if (!fishModule->removeKey(where.toStdString())) {
        appendTo(target, LineKind::Error, QString(), tr("No FiSH key for %1.").arg(where));
        return;
    }
    storeFishKey(active_, where, nullptr);
    appendTo(target, LineKind::Server, QString(),
             tr("FiSH: %1 is no longer encrypted. What you say there now goes in the clear.").arg(where));
}

void MainWindow::cmdShowKey(const QString& target, const QString& rest) {
    FishModule* fishModule = fishHere(target);
    if (fishModule == nullptr) {
        return;
    }
    const QString where = rest.trimmed().isEmpty() ? target : rest.trimmed();
    if (where.isEmpty()) {
        usageError(target, QStringLiteral("showkey"));
        return;
    }
    const fish::Key* key = fishModule->key(where.toStdString());
    if (key == nullptr) {
        appendTo(target, LineKind::Error, QString(), tr("No FiSH key for %1.").arg(where));
        return;
    }
    // Shown, never sent: this is a local line.
    appendTo(target, LineKind::Server, QString(),
             tr("FiSH key for %1: %2").arg(where, qs(key->typed())), QString(), false);
}

void MainWindow::cmdKeyx(const QString& target, const QString& rest) {
    FishModule* fishModule = fishHere(target);
    if (fishModule == nullptr) {
        return;
    }
    QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    bool cbc = true;
    if (!words.isEmpty() && words.first().compare(QStringLiteral("-ecb"), Qt::CaseInsensitive) == 0) {
        cbc = false;
        words.removeFirst();
    }
    const QString nick = words.isEmpty() ? target : words.first();
    if (nick.isEmpty() || active_->session().network().isChannel(nick.toStdString())) {
        appendTo(target, LineKind::Error, QString(),
                 tr("A key exchange is with one person: /keyx <nick>, or use it in their query. "
                    "For a channel, agree on a key and /setkey it."));
        return;
    }
    if (!fishModule->startKeyExchange(nick.toStdString(), cbc)) {
        appendTo(target, LineKind::Error, QString(), tr("Could not start a key exchange."));
        return;
    }
    appendTo(target, LineKind::Server, QString(),
             tr("FiSH: key exchange sent to %1 (%2); waiting for their client to answer.")
                 .arg(nick, cbc ? tr("CBC") : tr("ECB")));
}
#endif


// --- modules --------------------------------------------------------------

namespace {

struct ModuleInfo {
    const char* name;
    const char* description;
    bool built;
};

const std::vector<ModuleInfo>& knownModules() {
    static const std::vector<ModuleInfo> modules = {
        {"fish", QT_TRANSLATE_NOOP("MainWindow", "FiSH: Blowfish-encrypted channels and queries"),
#ifdef MIRACLE_HAVE_FISH
         true
#else
         false
#endif
        },
    };
    return modules;
}

}  // namespace

bool MainWindow::moduleEnabled(const QString& name) {
    return QSettings().value(QStringLiteral("modules/") + name, false).toBool();
}

void MainWindow::applyModules() {
#ifdef MIRACLE_HAVE_FISH
    const bool fishOn = moduleEnabled(QStringLiteral("fish"));
    for (const auto& server : servers_) {
        server->setFishEnabled(fishOn);
    }
#endif
}

void MainWindow::cmdModule(const QString& target, const QString& rest) {
    const auto [verb, name] = firstWord(rest);
    if (verb.isEmpty() || verb.compare(QStringLiteral("list"), Qt::CaseInsensitive) == 0) {
        appendTo(target, LineKind::Server, QString(), tr("Modules:"));
        for (const ModuleInfo& module : knownModules()) {
            const QString state = !module.built ? tr("not built in")
                                  : moduleEnabled(QString::fromLatin1(module.name)) ? tr("on")
                                                                                     : tr("off");
            appendTo(target, LineKind::Server, QString(),
                     QStringLiteral("  %1 — %2 [%3]")
                         .arg(QString::fromLatin1(module.name), tr(module.description), state));
        }
        return;
    }
    const bool load = verb.compare(QStringLiteral("load"), Qt::CaseInsensitive) == 0 ||
                      verb.compare(QStringLiteral("on"), Qt::CaseInsensitive) == 0;
    const bool unload = verb.compare(QStringLiteral("unload"), Qt::CaseInsensitive) == 0 ||
                        verb.compare(QStringLiteral("off"), Qt::CaseInsensitive) == 0;
    if ((!load && !unload) || name.isEmpty()) {
        usageError(target, QStringLiteral("module"));
        return;
    }
    const QString wanted = name.toLower();
    const auto found = std::find_if(knownModules().begin(), knownModules().end(),
                                    [&](const ModuleInfo& m) { return wanted == QLatin1String(m.name); });
    if (found == knownModules().end()) {
        appendTo(target, LineKind::Error, QString(), tr("No module called %1. /module lists them.").arg(name));
        return;
    }
    if (!found->built) {
        appendTo(target, LineKind::Error, QString(),
                 tr("The %1 module is not built into this copy of MiracleIRC.").arg(wanted));
        return;
    }
    QSettings().setValue(QStringLiteral("modules/") + wanted, load);
    applyModules();
    appendTo(target, LineKind::Server, QString(),
             load ? tr("Module %1 is on.").arg(wanted) : tr("Module %1 is off.").arg(wanted));
}

void MainWindow::cmdDcc(const QString& target, const QString& rest) {
    const auto [sub, remainder] = firstWord(rest);
    if (sub.compare(QStringLiteral("send"), Qt::CaseInsensitive) != 0) {
        usageError(target, QStringLiteral("dcc"));
        return;
    }
    auto [nick, path] = firstWord(remainder);
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("dcc"));
        return;
    }
    if (path.isEmpty()) {
        path = QFileDialog::getOpenFileName(this, tr("Send file to %1").arg(nick));
        if (path.isEmpty()) {
            return;  // cancelled
        }
    }
    dccManager_->offerFile(nick, path);
}

void MainWindow::cmdUnignore(const QString& target, const QString& rest) {
    const QString mask = normalizeMask(rest);
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("unignore"));
        return;
    }
    // A flood ignore is lifted by the mask it was announced with; matched
    // without regard to case, since hosts are.
    bool lifted = false;
    for (auto it = floodIgnores_.begin(); it != floodIgnores_.end();) {
        if (it.key().compare(mask, Qt::CaseInsensitive) == 0) {
            it = floodIgnores_.erase(it);
            lifted = true;
        } else {
            ++it;
        }
    }
    if (ignoreMasks_.removeAll(mask) > 0) {
        QSettings().setValue(QStringLiteral("ignore/masks"), ignoreMasks_);
        appendTo(target, LineKind::Server, QString(), tr("No longer ignoring %1.").arg(mask));
    } else if (lifted) {
        appendTo(target, LineKind::Server, QString(), tr("No longer ignoring %1.").arg(mask));
    } else {
        appendTo(target, LineKind::Error, QString(), tr("%1 is not on the ignore list.").arg(mask));
    }
}

void MainWindow::cmdServer(const QString& target, const QString& rest) {
    runConnectCommand(target, rest);
}

void MainWindow::cmdHelp(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    showHelp(target);
}

void MainWindow::cmdRaw(const QString& target, const QString& rest) {
    const ParseResult parsed = parse(rest.toStdString());
    if (!parsed.ok()) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Unparseable: %1").arg(qs(std::string(describe(parsed.error)))));
        return;
    }
    active_->session().send(parsed.message);
}

void MainWindow::cmdDisconnect(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    if (!active_->connection().isConnected()) {
        appendTo(target, LineKind::Error, QString(), tr("Not connected."));
        return;
    }
    active_->userQuit = true;  // a wanted drop: do not auto-reconnect
    active_->connection().disconnectFromServer();
}

void MainWindow::cmdQuit(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    quitting_ = true;
    // One reason on every open network. /quit ends the client, so it ends all
    // its connections, not only the one it was typed on.
    const std::string reason = rest.isEmpty() ? defaultQuitMessage() : rest.toStdString();
    for (const auto& server : servers_) {
        server->userQuit = true;  // quitting: no network should dial back
        if (server->connection().isConnected()) {
            server->session().quit(reason);
        }
    }
    close();
}

void MainWindow::runWhois(const QString& target, const QString& nick) {
    if (nick.trimmed().isEmpty()) {
        appendTo(target, LineKind::Error, QString(), tr("Usage: /whois <nick>"));
        return;
    }
    whoisTarget_ = target;
    whoisOutstanding_ = true;
    whoisFresh_ = true;
    // "WHOIS nick nick", not "WHOIS nick": the two-argument form routes the
    // question through the server the user is actually on, which is the only
    // one that knows their idle time and signon — a remote server answers the
    // one-argument form without either.
    const std::string who = nick.trimmed().toStdString();
    active_->session().sendCommand("WHOIS", {who, who});
}

namespace {

/// "2d 3h 4m", trimmed to the two largest units that are non-zero — a whois
/// that says someone has been idle for 187452 seconds has answered a
/// different question than the one that was asked.
QString humanDuration(qint64 seconds) {
    if (seconds <= 0) {
        return QCoreApplication::translate("MainWindow", "a moment");
    }
    const qint64 units[] = {seconds / 86400, (seconds % 86400) / 3600, (seconds % 3600) / 60,
                            seconds % 60};
    const char* const suffixes[] = {"d", "h", "m", "s"};
    QStringList parts;
    for (int i = 0; i < 4 && parts.size() < 2; ++i) {
        if (units[i] > 0 || !parts.isEmpty()) {
            parts.append(QStringLiteral("%1%2").arg(units[i]).arg(QLatin1String(suffixes[i])));
        }
    }
    return parts.join(QLatin1Char(' '));
}

}  // namespace

void MainWindow::padWhoisWindow() {
    // The window the answer is going to — or, as appendTo would have it, the
    // status window when that one has been closed in the meantime.
    ChatWindow* window = findWindow(whoisTarget_);
    if (window == nullptr) {
        window = statusWindow();
    }
    window->chatView()->padLastLine();
}

bool MainWindow::showWhoisNumeric(int code, const QString& text, const QStringList& params) {
    // params[0] is always our own nick; params[1] is who was asked about.
    const QString nick = params.value(1);

    // While a WHOIS is in flight the replies belong to the window it was
    // asked from. Outside one they are unsolicited — a server volunteering
    // something — and belong where the rest of the server's chatter goes.
    // appendTo falls back to the status window on its own if that window has
    // been closed in the meantime.
    const QString where = whoisOutstanding_ ? whoisTarget_ : kStatusKey;
    // No link hunting in a whois: the user@host it prints is a hostmask, and
    // an address nobody can write to should not look like one.
    const auto line = [&](const QString& body) {
        // Space before the first line of an answer we asked for; unsolicited
        // lines are not a block and get none.
        if (whoisOutstanding_ && std::exchange(whoisFresh_, false)) {
            padWhoisWindow();
        }
        appendTo(where, LineKind::Server, QString(), body, QString(), false);
    };

    switch (code) {
        case 311:  // RPL_WHOISUSER
            line(tr("%1 is %2@%3 (%4)").arg(nick, params.value(2), params.value(3), text));
            return true;
        case 312:  // RPL_WHOISSERVER
            line(tr("%1 is on %2 (%3)").arg(nick, params.value(2), text));
            return true;
        case 319:  // RPL_WHOISCHANNELS
            line(tr("%1 is on %2").arg(nick, text));
            return true;
        case 317: {  // RPL_WHOISIDLE
            const QString idle = humanDuration(params.value(2).toLongLong());
            const qint64 signon = params.value(3).toLongLong();
            if (signon > 0) {
                line(tr("%1 has been idle %2, online since %3")
                         .arg(nick, idle,
                              QDateTime::fromSecsSinceEpoch(signon).toString(
                                  QStringLiteral("yyyy-MM-dd HH:mm"))));
            } else {
                line(tr("%1 has been idle %2").arg(nick, idle));
            }
            return true;
        }
        case 330:  // RPL_WHOISACCOUNT — "<nick> <account> :is logged in as"
            line(tr("%1 %2 %3").arg(nick, text, params.value(2)));
            return true;
        case 301:  // RPL_AWAY
            line(tr("%1 is away: %2").arg(nick, text));
            return true;
        case 318:  // RPL_ENDOFWHOIS
        case 369:  // RPL_ENDOFWHOWAS
            if (whoisOutstanding_ && !whoisFresh_) {
                padWhoisWindow();  // and after the last, before talk resumes
            }
            whoisOutstanding_ = false;
            whoisTarget_.clear();
            return true;
        case 401:  // ERR_NOSUCHNICK
        case 406:  // ERR_WASNOSUCHNICK
            // Only ours to claim while we are waiting for one; otherwise this
            // is a failed message to someone and belongs to the status window.
            if (!whoisOutstanding_) {
                return false;
            }
            if (std::exchange(whoisFresh_, false)) {
                padWhoisWindow();
            }
            appendTo(where, LineKind::Error, QString(), tr("%1: %2").arg(nick, text));
            padWhoisWindow();
            whoisOutstanding_ = false;
            whoisTarget_.clear();
            return true;
        case 275:  // RPL_WHOISSECURE, on the networks that use this number
        case 276:  // certificate fingerprint
        case 307:  // registered nick
        case 310:  // help mode / available for help
        case 313:  // RPL_WHOISOPERATOR
        case 314:  // RPL_WHOWASUSER
        case 320:  // extra info, wording entirely up to the network
        case 335:  // is a bot
        case 338:  // RPL_WHOISACTUALLY
        case 378:  // connecting from
        case 379:  // using modes
        case 671:  // RPL_WHOISSECURE
            // The server's own wording is already a sentence about the nick;
            // all it is missing is who it is about.
            line(nick.isEmpty() ? text : tr("%1 %2").arg(nick, text));
            return true;
        default:
            return false;
    }
}

void MainWindow::openBanList(ServerConnection* server, const QString& channel) {
    if (server == nullptr || !server->session().registered()) {
        return;
    }
    const QString key = windowKey(server, channel);
    QPointer<BanListDialog> list = banLists_.value(key);
    if (list == nullptr) {
        // EXCEPTS in ISUPPORT, or e among the list modes, says the network
        // has +e; without either the tab would only ever be empty.
        const auto& isupport = server->session().network().isupport();
        const bool exceptions =
            isupport.has("EXCEPTS") || isupport.chanModes().list.find('e') != std::string::npos;
        list = new BanListDialog(channel, exceptions, this);
        banLists_.insert(key, list);
        connect(list, &QObject::destroyed, this, [this, key]() { banLists_.remove(key); });
        connect(list, &BanListDialog::listRequested, this,
                [this, server](const QString& where, char mode) {
                    requestBanList(server, where, mode);
                });
        connect(list, &BanListDialog::modeRequested, this,
                [server](const QString& where, const QString& change, const QStringList& masks) {
                    // One MODE per mask keeps each line inside the server's
                    // MODES limit without having to read it.
                    for (const QString& mask : masks) {
                        server->session().sendCommand(
                            "MODE", {where.toStdString(), change.toStdString(), mask.toStdString()});
                    }
                });
        requestBanList(server, channel, 'b');
        if (exceptions) {
            requestBanList(server, channel, 'e');
        }
    }
    const QString mine = prefixIn(server, channel, qs(server->session().network().myNick()));
    list->setCanEdit(!mine.isEmpty() && mine != QStringLiteral("+"));
    list->show();
    list->raise();
    list->activateWindow();
}

void MainWindow::requestBanList(ServerConnection* server, const QString& channel, char mode) {
    if (const QPointer<BanListDialog> list = banLists_.value(windowKey(server, channel));
        list != nullptr) {
        list->beginList(mode);
    }
    server->session().sendCommand("MODE", {channel.toStdString(), std::string(1, mode)});
}

bool MainWindow::banListNumeric(ServerConnection* server, int code, const QStringList& params) {
    char mode = '\0';
    bool end = false;
    switch (code) {
        case 367: mode = 'b'; break;               // RPL_BANLIST
        case 368: mode = 'b'; end = true; break;   // RPL_ENDOFBANLIST
        case 348: mode = 'e'; break;               // RPL_EXCEPTLIST
        case 349: mode = 'e'; end = true; break;   // RPL_ENDOFEXCEPTLIST
        default: return false;
    }
    // <me> <channel> <mask> [<setter> <time>]  /  <me> <channel> :End of ...
    if (params.size() < 2) {
        return false;
    }
    const QString channel = params.at(1);
    const QPointer<BanListDialog> list = banLists_.value(windowKey(server, channel));
    if (end) {
        if (list != nullptr) {
            list->endList(mode);
        } else {
            appendTo(server, channel, LineKind::Server, QString(),
                     mode == 'b' ? tr("End of ban list.") : tr("End of exception list."));
        }
        return true;
    }
    if (params.size() < 3) {
        return false;
    }
    const QString mask = params.at(2);
    const QString setBy = params.size() > 3 ? params.at(3) : QString();
    const qint64 when = params.size() > 4 ? params.at(4).toLongLong() : 0;
    if (list != nullptr) {
        list->addEntry(mode, mask, setBy, when);
        return true;
    }
    QString line = (mode == 'b' ? tr("Ban: %1") : tr("Exception: %1")).arg(mask);
    if (!setBy.isEmpty()) {
        line += tr(" — set by %1").arg(setBy.section(QLatin1Char('!'), 0, 0));
    }
    if (when > 0) {
        line += tr(" on %1").arg(QDateTime::fromSecsSinceEpoch(when).toString(
            QStringLiteral("yyyy-MM-dd HH:mm")));
    }
    appendTo(server, channel, LineKind::Server, QString(), line);
    return true;
}

bool MainWindow::showListNumeric(int code, const QString& text,
                                 const QStringList& params) {
    // These are the numerics whose useful content is in the parameters rather
    // than the trailing text. The generic fallback prints only the trailing
    // text, which for a LIST reply is the topic with the channel name and the
    // member count thrown away — an answer to a question nobody asked.
    // When the channel-list window is open, LIST replies fill it rather than
    // scrolling past in the status window.
    const bool toDialog = channelList_ != nullptr && channelList_->isVisible();

    switch (code) {
        case 321:  // RPL_LISTSTART
            if (toDialog) {
                return true;  // the window showed its own "loading" already
            }
            appendTo(kStatusKey, LineKind::Server, QString(), tr("Channel list:"));
            return true;

        case 322: {  // RPL_LIST: <me> <channel> <visible> :<topic>
            if (params.size() < 3) {
                return false;
            }
            const QString channel = params.at(1);
            const QString users = params.at(2);
            if (toDialog) {
                channelList_->addChannel(channel, users.toInt(), text);
                return true;
            }
            if (text.isEmpty()) {
                appendTo(kStatusKey, LineKind::Server, QString(),
                         tr("%1 (%2)").arg(channel, users));
            } else {
                appendTo(kStatusKey, LineKind::Server, QString(),
                         tr("%1 (%2) — %3").arg(channel, users, text));
            }
            return true;
        }

        case 323:  // RPL_LISTEND
            if (toDialog) {
                channelList_->endList();
                return true;
            }
            appendTo(kStatusKey, LineKind::Server, QString(), tr("End of channel list."));
            return true;

        case 333: {  // RPL_TOPICWHOTIME: <me> <channel> <setter> <settime>
            // The companion to 332: 332 carries the topic, this says who set
            // it and when. Shown on its own line under the topic, so the two
            // read as topic-then-attribution.
            if (params.size() < 4) {
                return false;
            }
            const QString channel = params.at(1);
            const QString setter = params.at(2).section(QLatin1Char('!'), 0, 0);
            const qint64 when = params.at(3).toLongLong();
            const QString stamp =
                when > 0 ? QDateTime::fromSecsSinceEpoch(when).toString(
                               QStringLiteral("yyyy-MM-dd HH:mm"))
                         : tr("an unknown time");
            appendTo(channel, LineKind::Topic, QString(),
                     tr("Set by %1 on %2").arg(setter, stamp));
            return true;
        }

        case 364: {  // RPL_LINKS: <me> <server> <uplink> :<hops> <description>
            // The generic fallback would print only "<hops> <description>",
            // which leaves out the one thing asked for: the server's name.
            if (params.size() < 3) {
                return false;
            }
            const QString name = params.at(1);
            const QString uplink = params.at(2);
            const QString hops = text.section(QLatin1Char(' '), 0, 0);
            const QString description = text.section(QLatin1Char(' '), 1).trimmed();
            QString line = name;
            if (uplink.compare(name, Qt::CaseInsensitive) != 0) {
                line += tr("  via %1").arg(uplink);
            }
            if (!hops.isEmpty()) {
                line += tr("  [hops: %1]").arg(hops);
            }
            if (!description.isEmpty()) {
                line += QStringLiteral("  ") + description;
            }
            appendTo(kStatusKey, LineKind::Server, QString(), line);
            return true;
        }

        case 341: {  // RPL_INVITING: <me> <nick> <channel>, no trailing text at all
            if (params.size() < 3) {
                return false;
            }
            appendTo(params.at(2), LineKind::Server, QString(),
                     tr("Invited %1 to %2").arg(params.at(1), params.at(2)));
            return true;
        }

        default:
            return false;
    }
}

void MainWindow::runConnectCommand(const QString& target, const QString& rest) {
    const QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty()) {
        showConnectDialog();
        return;
    }

    int port = -1;
    bool useTls = true;
    bool allowInvalid = false;
    bool newNetwork = false;  // -m: open in a new network rather than this one

    // Flags are pulled out first, wherever they sit, so "-m host" and
    // "host -m" mean the same thing. What is left over is the host and,
    // optionally, a bare port.
    const QString usage =
        tr("Usage: /server [-m] <host>[:port] [port] [-plain] [-insecure]");
    QStringList positionals;
    for (const QString& word : words) {
        if (word == QStringLiteral("-plain") || word == QStringLiteral("-notls")) {
            useTls = false;
        } else if (word == QStringLiteral("-insecure")) {
            allowInvalid = true;
        } else if (word == QStringLiteral("-m")) {
            newNetwork = true;
        } else if (word.startsWith(QLatin1Char('-'))) {
            appendTo(target, LineKind::Error, QString(), usage);
            return;
        } else {
            positionals.append(word);
        }
    }
    if (positionals.isEmpty()) {
        appendTo(target, LineKind::Error, QString(), usage);
        return;
    }

    QString host = positionals.first();

    // "host:port", and "[::1]:port" for an address literal — the brackets are
    // what tells a trailing port apart from another group of an IPv6 address,
    // so a bare "::1" is a host and never a host with a port.
    if (host.startsWith(QLatin1Char('['))) {
        const int close = host.indexOf(QLatin1Char(']'));
        if (close < 0) {
            appendTo(target, LineKind::Error, QString(),
                     tr("Unterminated address literal: %1").arg(host));
            return;
        }
        const QString suffix = host.mid(close + 1);
        if (!suffix.isEmpty()) {
            bool ok = false;
            port = suffix.startsWith(QLatin1Char(':')) ? suffix.mid(1).toInt(&ok) : 0;
            if (!ok) {
                appendTo(target, LineKind::Error, QString(),
                         tr("Not a port: %1").arg(suffix));
                return;
            }
        }
        host = host.mid(1, close - 1);
    } else if (host.count(QLatin1Char(':')) == 1) {
        const int colon = host.indexOf(QLatin1Char(':'));
        bool ok = false;
        port = host.mid(colon + 1).toInt(&ok);
        if (!ok) {
            appendTo(target, LineKind::Error, QString(),
                     tr("Not a port: %1").arg(host.mid(colon + 1)));
            return;
        }
        host = host.left(colon);
    }

    // Any further positional is a bare port, as in "/server host 6667".
    for (const QString& word : positionals.mid(1)) {
        bool ok = false;
        const int number = word.toInt(&ok);
        if (!ok) {
            appendTo(target, LineKind::Error, QString(), usage);
            return;
        }
        port = number;
    }

    if (port < 0) {
        port = useTls ? 6697 : 6667;  // the conventional TLS and plain IRC ports
    }
    if (port < 1 || port > 65535) {
        appendTo(target, LineKind::Error, QString(), tr("Port out of range: %1").arg(port));
        return;
    }
    if (host.isEmpty()) {
        appendTo(target, LineKind::Error, QString(), usage);
        return;
    }

    // -m opens the connection in a new network of its own, carrying the current
    // network's identity. addServer makes it the active one, so the connect
    // below dials it rather than the network the command was typed on.
    if (newNetwork) {
        addServer(active_->session().config(), host);
    }
    connectToServer(host, static_cast<std::uint16_t>(port), useTls, allowInvalid);
}

void MainWindow::showHelp(const QString& target) {
    // Printed straight out of the command table, so this cannot describe a
    // command that is not there or miss one that is.
    appendTo(target, LineKind::Server, QString(), tr("Commands:"));

    std::size_t width = 0;
    for (const CommandSpec& spec : commandTable()) {
        width = std::max(width, std::strlen(spec.usage));
    }

    for (const CommandSpec& spec : commandTable()) {
        const QString usage = QString::fromLatin1(spec.usage);
        appendTo(target, LineKind::Server, QString(),
                 QStringLiteral("%1  %2")
                     .arg(usage, -static_cast<int>(width))
                     .arg(QString::fromLatin1(spec.summary)));
    }
    appendTo(target, LineKind::Server, QString(),
             tr("//text                     send a line that starts with a slash"));

    appendTo(target, LineKind::Server, QString(), tr("Server queries:"));
    std::size_t queryWidth = 0;
    for (const OperSpec& spec : queryTable()) {
        queryWidth = std::max(queryWidth, std::strlen(spec.usage));
    }
    for (const OperSpec& spec : queryTable()) {
        appendTo(target, LineKind::Server, QString(),
                 QStringLiteral("%1  %2")
                     .arg(QString::fromLatin1(spec.usage), -static_cast<int>(queryWidth))
                     .arg(QString::fromLatin1(spec.summary)));
    }

    appendTo(target, LineKind::Server, QString(),
             tr("Operator commands (what a server offers varies; it says so if not):"));
    std::size_t operWidth = 0;
    for (const OperSpec& spec : operTable()) {
        operWidth = std::max(operWidth, std::strlen(spec.usage));
    }
    for (const OperSpec& spec : operTable()) {
        appendTo(target, LineKind::Server, QString(),
                 QStringLiteral("%1  %2")
                     .arg(QString::fromLatin1(spec.usage), -static_cast<int>(operWidth))
                     .arg(QString::fromLatin1(spec.summary)));
    }
}

// --- chrome ---------------------------------------------------------------

void MainWindow::refreshTree() {
    tree_->clear();

    // The window in front, whether or not the client itself is: the current
    // sub-window survives the application losing focus, where the active one
    // does not, and the tree should not forget which window you were in.
    const QMdiSubWindow* current = mdi_->currentSubWindow();
    const ChatWindow* front =
        current != nullptr ? qobject_cast<const ChatWindow*>(current->widget()) : nullptr;

    QFont bold = tree_->font();
    bold.setBold(true);

    // One top-level node per open network, in the order they were opened, with
    // that network's channels and queries beneath it. The active network's
    // node is drawn bold so it is clear which one input is going to.
    for (const auto& server : servers_) {
        auto* networkItem = new QTreeWidgetItem(tree_);
        const QString name = qs(std::string(server->session().network().name()));
        // Cache the live name as the node's label. It survives a disconnect,
        // which blanks the live name, so the node keeps its identity rather
        // than reverting to "(not connected)".
        if (!name.isEmpty()) {
            server->displayName = name;
        }
        networkItem->setText(0, name.isEmpty()
                                    ? (server->displayName.isEmpty() ? tr("(not connected)")
                                                                     : server->displayName)
                                    : name);
        // The network row activates that network's status window.
        networkItem->setData(0, Qt::UserRole, windowKey(server.get(), QString()));
        networkItem->setText(1, QStringLiteral("\u2715"));
        networkItem->setToolTip(1, tr("Disconnect and close this network"));
        networkItem->setForeground(1, theme_.dim);
        networkItem->setExpanded(true);
        if (front != nullptr && front->server() == server.get() && front->target().isEmpty()) {
            networkItem->setData(0, kFrontRole, theme_.selection);
        }
        if (server.get() == active_) {
            networkItem->setFont(0, bold);
        }

        // The windows belonging to this network, sorted by name. windows_ is
        // one flat map across all networks, so it is filtered by owner here.
        std::vector<ChatWindow*> owned;
        for (auto it = windows_.constBegin(); it != windows_.constEnd(); ++it) {
            ChatWindow* window = it.value();
            if (window->server() == server.get() && !window->target().isEmpty()) {
                owned.push_back(window);
            }
        }
        std::sort(owned.begin(), owned.end(), [](ChatWindow* a, ChatWindow* b) {
            return a->target().compare(b->target(), Qt::CaseInsensitive) < 0;
        });

        for (ChatWindow* window : owned) {
            auto* item = new QTreeWidgetItem(networkItem);
            // A query says how many lines are waiting in it, as it no longer
            // comes to the front by itself.
            item->setText(0, window->kind() == WindowKind::Query && window->unreadLines() > 0
                                 ? tr("%1 (%2)").arg(window->target()).arg(window->unreadLines())
                                 : window->target());
            item->setData(0, Qt::UserRole, windowKey(server.get(), window->target()));
            // No close mark on a window: the name gets the whole row, so the
            // frame around the front one goes round the row and not a cell.
            item->setFirstColumnSpanned(true);
            if (window == front) {
                item->setData(0, kFrontRole, theme_.selection);
            }
            // Anything unread goes bold; the colour says what kind of unread
            // it is — someone spoke, something happened, or you were named.
            switch (window->activity()) {
                case ChatWindow::Activity::Highlight:
                    item->setFont(0, bold);
                    item->setForeground(0, theme_.activityHighlight);
                    break;
                case ChatWindow::Activity::Message:
                    item->setFont(0, bold);
                    item->setForeground(0, theme_.activityMessage);
                    break;
                case ChatWindow::Activity::Event:
                    item->setFont(0, bold);
                    item->setForeground(0, theme_.activityEvent);
                    break;
                case ChatWindow::Activity::None:
                    break;
            }
        }
    }
}

void MainWindow::updateStatusBar() {
    const QString nick = qs(active_->session().network().myNick());
    statusNick_->setText(nick.isEmpty() ? tr("no nick") : nick);
    statusServer_->setText(active_->session().registered() ? qs(std::string(active_->session().network().name()))
                                                 : tr("offline"));
    statusLag_->setText(QString());
    setWindowTitle(nick.isEmpty() ? tr("MiracleIRC")
                                  : tr("MiracleIRC — %1").arg(nick));
    updateConnectAction();
}

void MainWindow::autoJoin(const QString& channel) {
    // Called before the window is shown, for the --channel flag: there is only
    // the first network then, and it is the one that channel belongs to.
    servers_.front()->pendingJoins.append(channel);
}

void MainWindow::saveOpenNetworks() {
    QSettings settings;
    // Cleared first: beginWriteArray leaves entries past the new end in place,
    // so an old, longer list would otherwise show through.
    settings.remove(QStringLiteral("session/networks"));
    settings.beginWriteArray(QStringLiteral("session/networks"));
    int idx = 0;
    for (const auto& server : servers_) {
        // Open means connected, or dropped and on its way back: a network
        // waiting out a lost internet connection is still one the user has
        // open. One closed or disconnected on purpose is not.
        if (server->host.isEmpty() ||
            (!server->connection().isConnected() && server->userQuit)) {
            continue;
        }
        settings.setArrayIndex(idx++);
        settings.setValue(QStringLiteral("host"), server->host);
        settings.setValue(QStringLiteral("port"), server->port);
        settings.setValue(QStringLiteral("tls"), server->tls);
        // The server password, so a reconnect to a bouncer or a locked server
        // authenticates on its own next launch. Stored in the clear, like every
        // other setting here — the same trust the whole config file already
        // asks for; a keyring is a later refinement.
        settings.setValue(QStringLiteral("password"),
                          qs(server->session().config().password));
        settings.setValue(QStringLiteral("saslAccount"),
                          qs(server->session().config().saslAccount));
        settings.setValue(QStringLiteral("saslPassword"),
                          qs(server->session().config().saslPassword));
        // The identity this network was dialled with, not just its
        // credentials. A bouncer tells its networks apart by the user name —
        // "jonaz/efnet" against "jonaz/ircnet" — so restoring every network
        // with one shared identity lands them all on whichever network the
        // bouncer defaults to, and then each one's saved channels are joined
        // there: every channel on every network, which is exactly what it
        // looked like.
        settings.setValue(QStringLiteral("nick"), qs(server->session().config().nick));
        settings.setValue(QStringLiteral("user"), qs(server->session().config().user));
        settings.setValue(QStringLiteral("realName"),
                          qs(server->session().config().realName));
        QStringList alternatives;
        for (const std::string& alt : server->session().config().alternativeNicks) {
            alternatives.append(qs(alt));
        }
        settings.setValue(QStringLiteral("alternativeNicks"), alternatives);
        QStringList onConnect;
        for (const std::string& line : server->session().config().connectCommands) {
            onConnect.append(qs(line));
        }
        settings.setValue(QStringLiteral("connectCommands"), onConnect);
        settings.setValue(QStringLiteral("network"), server->displayName);
        // What it is on, plus what it is still waiting to join: a network
        // saved between dialling and registering would otherwise be written
        // out with no channels at all.
        QStringList channels = server->channels;
        for (const QString& pending : server->pendingJoins) {
            if (!channels.contains(pending, Qt::CaseInsensitive)) {
                channels.append(pending);
            }
        }
        settings.setValue(QStringLiteral("channels"), channels);
    }
    settings.endArray();
}

void MainWindow::scheduleSessionSave() {
    if (!quitting_) {
        sessionSaveTimer_->start();
    }
}

void MainWindow::rememberChannel(ServerConnection* server, const QString& channel) {
    if (!server->channels.contains(channel, Qt::CaseInsensitive)) {
        server->channels.append(channel);
        scheduleSessionSave();
    }
}

void MainWindow::forgetChannel(ServerConnection* server, const QString& channel) {
    if (server->channels.removeIf([&channel](const QString& known) {
            return known.compare(channel, Qt::CaseInsensitive) == 0;
        }) > 0) {
        scheduleSessionSave();
    }
}

void MainWindow::choosePlaybackFile(ServerConnection* server, const QString& target) {
    if (!ownsServer(server)) {
        return;
    }
    QSettings settings;
    const QString startIn =
        settings.value(QStringLiteral("play/lastDir"), QDir::homePath()).toString();
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Play into %1").arg(target), startIn,
        tr("Text and ASCII art (*.txt *.asc *.nfo *.diz);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    settings.setValue(QStringLiteral("play/lastDir"), QFileInfo(path).absolutePath());
    startPlayback(server, target, path);
}

void MainWindow::startPlayback(ServerConnection* server, const QString& target,
                               const QString& path) {
    if (!ownsServer(server)) {
        return;
    }
    const QString name = QFileInfo(path).fileName();
    for (const Playback& running : std::as_const(playbacks_)) {
        if (running.server == server) {
            appendTo(server, target, LineKind::Error, QString(),
                     tr("Already playing %1 into %2 on this network; stop that first.")
                         .arg(running.name, running.target));
            return;
        }
    }
    if (!server->connection().isConnected() || !server->session().registered()) {
        appendTo(server, target, LineKind::Error, QString(), tr("Not connected."));
        return;
    }

    // A megabyte of text is some thirty thousand lines — half a day of
    // playing. Anything that size was picked by mistake.
    constexpr qint64 kMaxBytes = 1 << 20;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        appendTo(server, target, LineKind::Error, QString(),
                 tr("Could not read %1: %2").arg(path, file.errorString()));
        return;
    }
    if (file.size() > kMaxBytes) {
        appendTo(server, target, LineKind::Error, QString(),
                 tr("%1 is too big to play (over a megabyte).").arg(name));
        return;
    }

    Playback playback;
    playback.server = server;
    playback.target = target;
    playback.name = name;
    playback.lines = asciiPlayLines(file.readAll(), name);
    if (playback.lines.isEmpty()) {
        appendTo(server, target, LineKind::Error, QString(), tr("%1 is empty.").arg(name));
        return;
    }

    // All at once by default: the whole picture lands together, which is what
    // ASCII art is for. Through a bouncer that is safe, since ZNC paces what it
    // forwards to the network; straight to a strict server a long file can
    // trip its flood limit, and play/delayMs (milliseconds per line, 250 or
    // more) brings back a line at a time for that.
    const int configuredDelay = QSettings().value(QStringLiteral("play/delayMs"), 0).toInt();
    if (configuredDelay <= 0) {
        const std::string to = target.toStdString();
        const QString me = qs(server->session().network().myNick());
        for (const QString& line : std::as_const(playback.lines)) {
            server->session().privmsg(to, line.toStdString());
            appendTo(server, target, LineKind::OwnMessage, me, line);
        }
        appendTo(server, target, LineKind::Server, QString(),
                 tr("Played %1: %2.")
                     .arg(name, playback.lines.size() == 1
                                    ? tr("one line")
                                    : tr("%1 lines").arg(playback.lines.size())));
        return;
    }

    const int delayMs = std::max(250, configuredDelay);
    const qint64 seconds = static_cast<qint64>(playback.lines.size()) * delayMs / 1000;
    appendTo(server, target, LineKind::Server, QString(),
             tr("Playing %1: %2, about %3. Right-click to stop.")
                 .arg(name,
                      playback.lines.size() == 1
                          ? tr("one line")
                          : tr("%1 lines").arg(playback.lines.size()),
                      seconds < 90 ? tr("%1 s").arg(seconds)
                                   : tr("%1 min").arg((seconds + 30) / 60)));

    playbacks_.insert(windowKey(server, target), playback);
    playbackTimer_->setInterval(delayMs);
    if (!playbackTimer_->isActive()) {
        playbackTimer_->start();
    }
    playbackTick();  // the first line now, not a pause from now
}

void MainWindow::stopPlayback(const QString& key) {
    const auto it = playbacks_.constFind(key);
    if (it == playbacks_.constEnd()) {
        return;
    }
    const Playback playback = it.value();
    playbacks_.erase(it);
    if (ownsServer(playback.server) && findWindow(playback.server, playback.target) != nullptr) {
        appendTo(playback.server, playback.target, LineKind::Server, QString(),
                 tr("Stopped playing %1 after %2 of %3 lines.")
                     .arg(playback.name)
                     .arg(playback.next)
                     .arg(playback.lines.size()));
    }
    if (playbacks_.isEmpty()) {
        playbackTimer_->stop();
    }
}

void MainWindow::playbackTick() {
    const QStringList keys = playbacks_.keys();
    for (const QString& key : keys) {
        Playback& playback = playbacks_[key];
        ServerConnection* server = playback.server;
        // The network gone, the connection dropped, or the window closed: the
        // rest of the file has nowhere to go. Picking up again after a
        // reconnect would land the second half of a picture minutes later.
        if (!ownsServer(server) || !server->connection().isConnected() ||
            findWindow(server, playback.target) == nullptr) {
            stopPlayback(key);
            continue;
        }
        const QString line = playback.lines.at(playback.next++);
        server->session().privmsg(playback.target.toStdString(), line.toStdString());
        appendTo(server, playback.target, LineKind::OwnMessage,
                 qs(server->session().network().myNick()), line);
        if (playback.next >= playback.lines.size()) {
            const Playback done = playback;
            playbacks_.remove(key);
            appendTo(server, done.target, LineKind::Server, QString(),
                     tr("Finished playing %1.").arg(done.name));
        }
    }
    if (playbacks_.isEmpty()) {
        playbackTimer_->stop();
    }
}

void MainWindow::restoreOpenNetworks() {
    QSettings settings;

    struct Saved {
        QString host;
        std::uint16_t port = 6697;
        bool tls = true;
        QString password;
        QString saslAccount;
        QString saslPassword;
        QString nick;
        QString user;
        QString realName;
        QStringList alternativeNicks;
        QStringList connectCommands;
        QString network;
        QStringList channels;
    };
    std::vector<Saved> saved;
    const int count = settings.beginReadArray(QStringLiteral("session/networks"));
    saved.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        Saved s;
        s.host = settings.value(QStringLiteral("host")).toString();
        if (s.host.isEmpty()) {
            continue;
        }
        s.port = static_cast<std::uint16_t>(
            settings.value(QStringLiteral("port"), 6697).toUInt());
        s.tls = settings.value(QStringLiteral("tls"), true).toBool();
        s.password = settings.value(QStringLiteral("password")).toString();
        s.saslAccount = settings.value(QStringLiteral("saslAccount")).toString();
        s.saslPassword = settings.value(QStringLiteral("saslPassword")).toString();
        s.nick = settings.value(QStringLiteral("nick")).toString();
        s.user = settings.value(QStringLiteral("user")).toString();
        s.realName = settings.value(QStringLiteral("realName")).toString();
        s.alternativeNicks =
            settings.value(QStringLiteral("alternativeNicks")).toStringList();
        s.connectCommands = settings.value(QStringLiteral("connectCommands")).toStringList();
        s.network = settings.value(QStringLiteral("network")).toString();
        s.channels = settings.value(QStringLiteral("channels")).toStringList();
        saved.push_back(std::move(s));
    }
    settings.endArray();

    if (saved.empty()) {
        return;
    }

    // The identity to dial with: the first network's, overlaid by whatever the
    // Connect dialog saved. Applied to the first network too, so an auto-dial
    // uses the same nick a manual Connect would.
    SessionConfig baseConfig = servers_.front()->session().config();
    const QString savedNick = settings.value(QStringLiteral("identity/nick")).toString();
    if (!savedNick.isEmpty()) {
        baseConfig.nick = savedNick.toStdString();
    }
    const QString savedName = settings.value(QStringLiteral("identity/name")).toString();
    if (!savedName.isEmpty()) {
        baseConfig.realName = savedName.toStdString();
    }
    const QString savedUser = settings.value(QStringLiteral("identity/user")).toString();
    baseConfig.user = savedUser.isEmpty() ? baseConfig.nick : savedUser.toStdString();
    const QString savedAlt = settings.value(QStringLiteral("identity/alt")).toString();
    baseConfig.alternativeNicks =
        savedAlt.isEmpty() ? std::vector<std::string>{}
                           : std::vector<std::string>{savedAlt.toStdString()};

    for (std::size_t i = 0; i < saved.size(); ++i) {
        const Saved& s = saved[i];
        // Each network dials with the shared identity but its own credentials.
        // The shared identity is the fallback, not the rule: a network that
        // was dialled with one of its own keeps it, which is what lets two
        // bouncer networks come back as two networks.
        SessionConfig cfg = baseConfig;
        cfg.password = s.password.toStdString();
        cfg.saslAccount = s.saslAccount.toStdString();
        cfg.saslPassword = s.saslPassword.toStdString();
        if (!s.nick.isEmpty()) {
            cfg.nick = s.nick.toStdString();
        }
        if (!s.user.isEmpty()) {
            cfg.user = s.user.toStdString();
        }
        if (!s.realName.isEmpty()) {
            cfg.realName = s.realName.toStdString();
        }
        if (!s.alternativeNicks.isEmpty()) {
            cfg.alternativeNicks.clear();
            for (const QString& alt : s.alternativeNicks) {
                cfg.alternativeNicks.push_back(alt.toStdString());
            }
        }
        cfg.connectCommands.clear();
        for (const QString& line : s.connectCommands) {
            cfg.connectCommands.push_back(line.toStdString());
        }

        // The first saved network reuses the network the window opened with;
        // the rest each get a fresh one.
        ServerConnection* server;
        if (i == 0) {
            server = servers_.front().get();
            server->session().setConfig(cfg);
        } else {
            server = addServer(cfg, s.host);
        }
        server->pendingJoins += s.channels;
        server->expectedNetwork = s.network;
        active_ = server;
        connectToServer(s.host, s.port, s.tls);
    }

    // Leave the first network in front, as the one the user is likeliest to
    // want, rather than whichever dialled last.
    activateWindow(statusWindow(servers_.front().get()));
}

void MainWindow::connectToServer(const QString& host, std::uint16_t port, bool useTls,
                                 bool allowInvalidCertificates) {
    lastHost_ = host;
    lastPort_ = port;
    lastUseTls_ = useTls;

    // Remembered on the network itself too, so the set of open networks can be
    // written out on close and dialled again next launch.
    active_->host = host;
    active_->port = port;
    active_->tls = useTls;
    active_->userQuit = false;         // a fresh connect re-arms auto-reconnect
    active_->reconnectAttempts = 0;

    // Remembered across runs: the next launch's Connect goes straight here
    // without asking again. Only host, port and TLS — never the "trust an
    // invalid certificate" decision, which must be made afresh each time.
    QSettings settings;
    settings.setValue(QStringLiteral("server/host"), host);
    settings.setValue(QStringLiteral("server/port"), port);
    settings.setValue(QStringLiteral("server/tls"), useTls);

    active_->connection().setAllowInvalidCertificates(allowInvalidCertificates);
    active_->connection().connectToServer(host, port, useTls);
}

bool MainWindow::confirmCertificate(const QString& host, const QList<QSslError>& errors,
                                   const QSslCertificate& certificate) {
    // Keyed by the certificate itself, not just the host: a server that comes
    // back with a different certificate is a different question.
    const QString digest =
        QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex());
    const QString key = host + QLatin1Char('\n') + digest;
    if (trustedCertificates_.contains(key)) {
        return true;
    }

    QStringList reasons;
    reasons.reserve(errors.size());
    for (const QSslError& error : errors) {
        reasons.append(error.errorString());
    }

    QStringList details;
    const QStringList names = certificate.subjectInfo(QSslCertificate::CommonName);
    details.append(tr("Subject: %1").arg(names.isEmpty() ? tr("(none)") : names.join(", ")));
    const QStringList issuers = certificate.issuerInfo(QSslCertificate::CommonName);
    details.append(tr("Issuer: %1").arg(issuers.isEmpty() ? tr("(none)") : issuers.join(", ")));
    details.append(tr("Valid: %1 to %2")
                       .arg(certificate.effectiveDate().toString(Qt::ISODate),
                            certificate.expiryDate().toString(Qt::ISODate)));
    details.append(tr("SHA-256: %1").arg(digest));

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Certificate"));
    box.setTextFormat(Qt::PlainText);  // nothing here is ours to render as markup
    box.setText(tr("The certificate offered by %1 could not be verified.").arg(host));
    box.setInformativeText(reasons.join(QLatin1Char('\n')) + QLatin1Char('\n') +
                           tr("\nTrusting it means the connection is encrypted but the "
                              "server's identity is unconfirmed."));
    box.setDetailedText(details.join(QLatin1Char('\n')));

    // "Always" remembers this exact certificate across runs; "Once" trusts it
    // only until the client closes. Both are accept; refusing is the default,
    // so an accidental Return cannot accept a certificate the user has not read.
    QPushButton* always = box.addButton(tr("Always trust"), QMessageBox::AcceptRole);
    QPushButton* once = box.addButton(tr("Trust once"), QMessageBox::AcceptRole);
    QPushButton* reject = box.addButton(tr("Don't trust"), QMessageBox::RejectRole);
    box.setDefaultButton(reject);
    box.setEscapeButton(reject);
    box.exec();

    QAbstractButton* clicked = box.clickedButton();
    if (clicked != always && clicked != once) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Certificate for %1 not trusted.").arg(host));
        return false;
    }

    trustedCertificates_.insert(key);
    if (clicked == always) {
        // Persisted keyed by host and digest, so the next run trusts this same
        // certificate silently — but a different certificate from the same host
        // is still a fresh question.
        QSettings settings;
        QStringList stored =
            settings.value(QStringLiteral("security/trustedCertificates")).toStringList();
        if (!stored.contains(key)) {
            stored.append(key);
            settings.setValue(QStringLiteral("security/trustedCertificates"), stored);
        }
        appendTo(kStatusKey, LineKind::Server, QString(),
                 tr("Always trusting the certificate for %1 (SHA-256 %2).")
                     .arg(host, digest));
    } else {
        appendTo(kStatusKey, LineKind::Server, QString(),
                 tr("Trusting the certificate for %1 (SHA-256 %2) for this session.")
                     .arg(host, digest));
    }
    return true;
}

void MainWindow::showServerList() {
    ServerListDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted || !dialog.shouldConnect()) {
        return;
    }
    const ServerEntry entry = dialog.selectedEntry();
    if (entry.host.isEmpty()) {
        return;
    }

    // Start from the current identity so name and real name carry over, then
    // apply the entry's overrides.
    SessionConfig cfg = active_->session().config();
    if (!entry.nick.isEmpty()) {
        cfg.nick = entry.nick.toStdString();
    }
    if (entry.sasl) {
        cfg.saslAccount = entry.login.toStdString();
        cfg.saslPassword = entry.password.toStdString();
        cfg.password.clear();
    } else {
        cfg.saslAccount.clear();
        cfg.saslPassword.clear();
        cfg.password = entry.login.isEmpty()
                           ? entry.password.toStdString()
                           : (entry.login + QLatin1Char(':') + entry.password).toStdString();
    }
    cfg.connectCommands.clear();
    for (const QString& line : entry.connectCommands) {
        cfg.connectCommands.push_back(line.toStdString());
    }

    // A new network in its own window when the current one is busy, otherwise
    // the current one — the same rule the Connect dialog follows.
    const QString label = entry.name.isEmpty() ? entry.host : entry.name;
    ServerConnection* server;
    if (active_->connection().isConnected()) {
        server = addServer(cfg, label);
    } else {
        server = active_;
        server->session().setConfig(cfg);
        server->displayName = label;
        active_ = server;
    }
    server->pendingJoins = entry.channels;
    server->perform = entry.perform;
    active_ = server;
    connectToServer(entry.host, entry.port, entry.tls);
}

void MainWindow::showConnectDialog() {
    ConnectDialog dialog(this);

    // Prefill the identity from what the session is set to, overlaid by
    // whatever the dialog saved last time; and the server from the last one
    // connected to, with the recent list in the drop-down.
    QSettings settings;
    const SessionConfig& cfg = active_->session().config();
    const QString altDefault =
        cfg.alternativeNicks.empty() ? QString() : qs(cfg.alternativeNicks.front());
    dialog.setIdentity(
        settings.value(QStringLiteral("identity/nick"), qs(cfg.nick)).toString(),
        settings.value(QStringLiteral("identity/alt"), altDefault).toString(),
        settings.value(QStringLiteral("identity/name"), qs(cfg.realName)).toString(),
        settings.value(QStringLiteral("identity/user"), qs(cfg.user)).toString());
    dialog.setServerHistory(settings.value(QStringLiteral("server/history")).toStringList());
    dialog.setServer(lastHost_, lastPort_, lastUseTls_);
    // The credentials of the network being edited, so reconnecting to a
    // bouncer or a SASL network does not mean retyping them. A SASL account on
    // the config turns the checkbox on and fills login/password from it;
    // otherwise the fields carry the PASS.
    if (!cfg.saslAccount.empty()) {
        dialog.setUseSasl(true);
        dialog.setServerPassword(qs(cfg.saslAccount) + QLatin1Char(':') + qs(cfg.saslPassword));
    } else {
        dialog.setServerPassword(qs(cfg.password));
    }
    // The connect-time commands, so a saved bouncer login is not retyped.
    QStringList onConnect;
    for (const std::string& line : cfg.connectCommands) {
        onConnect.append(qs(line));
    }
    dialog.setConnectCommands(onConnect);
    // Default to a new network when the current one is already busy, so a
    // second Connect does the natural thing without a tick; on a free window
    // it stays off and Connect fills the window you are in.
    dialog.setNewNetworkDefault(active_->connection().isConnected());

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    // The identity the dialog carries. It becomes the new network's identity
    // when "new network" is set, and otherwise replaces the current one.
    SessionConfig next = cfg;
    if (!dialog.nick().isEmpty()) {
        next.nick = dialog.nick().toStdString();
    }
    if (!dialog.realName().isEmpty()) {
        next.realName = dialog.realName().toStdString();
    }
    next.user = dialog.user().isEmpty() ? next.nick : dialog.user().toStdString();
    next.alternativeNicks = dialog.alternative().isEmpty()
                                ? std::vector<std::string>{}
                                : std::vector<std::string>{dialog.alternative().toStdString()};
    // Login and password go to SASL or to PASS, never both: SASL authenticates
    // before registration, PASS is the plain server password.
    if (dialog.useSasl()) {
        next.saslAccount = dialog.login().toStdString();
        next.saslPassword = dialog.password().toStdString();
        next.password.clear();
    } else {
        next.password = dialog.serverPassword().toStdString();
        next.saslAccount.clear();
        next.saslPassword.clear();
    }
    next.connectCommands.clear();
    for (const QString& line : dialog.connectCommands()) {
        next.connectCommands.push_back(line.toStdString());
    }

    settings.setValue(QStringLiteral("identity/nick"), dialog.nick());
    settings.setValue(QStringLiteral("identity/alt"), dialog.alternative());
    settings.setValue(QStringLiteral("identity/name"), dialog.realName());
    settings.setValue(QStringLiteral("identity/user"), dialog.user());

    const bool opening = dialog.shouldConnect() && !dialog.host().isEmpty();
    // A saved network picked in the dialog names the tree node, and brings
    // the auto-join and perform the server list keeps for it.
    const ServerEntry saved = dialog.chosenNetwork();
    const QString label = saved.name.isEmpty() ? dialog.host() : saved.name;
    if (opening && dialog.newNetwork()) {
        // A fresh network in its own window, carrying this identity. addServer
        // makes it the active one, so the connectToServer below opens it.
        addServer(next, label);
    } else {
        // OK keeps the identity on the current network; Connect-on-this-network
        // does the same and then opens it just below.
        active_->session().setConfig(next);
        if (opening) {
            active_->displayName = label;
        }
    }
    if (opening && !saved.host.isEmpty()) {
        active_->pendingJoins = saved.channels;
        active_->perform = saved.perform;
    }

    // OK keeps the identity; Connect also opens the connection — on whichever
    // network is now active (the new one, or the current one).
    if (opening) {
        QStringList history = settings.value(QStringLiteral("server/history")).toStringList();
        history.removeAll(dialog.host());
        history.prepend(dialog.host());
        while (history.size() > 8) {
            history.removeLast();
        }
        settings.setValue(QStringLiteral("server/history"), history);
        connectToServer(dialog.host(), dialog.port(), dialog.useTls());
    }
}

// --- favourites ------------------------------------------------------------

QStringList MainWindow::favouriteChannels() const {
    QSettings settings;
    return settings.value(QStringLiteral("favourites/channels")).toStringList();
}

void MainWindow::setFavouriteChannels(const QStringList& channels) {
    QSettings settings;
    settings.setValue(QStringLiteral("favourites/channels"), channels);
}

void MainWindow::addCurrentToFavourites() {
    ChatWindow* window = activeWindow();
    if (window == nullptr || window->kind() != WindowKind::Channel) {
        return;
    }
    const QString channel = window->target();
    QStringList favourites = favouriteChannels();
    // Folded against what the network calls the same name, so #Foo and #foo
    // do not both end up on the list.
    for (const QString& existing : favourites) {
        if (key(existing) == key(channel)) {
            return;
        }
    }
    favourites.append(channel);
    setFavouriteChannels(favourites);
}

void MainWindow::rebuildFavouritesMenu() {
    QMenu* menu = favouritesButton_->menu();
    menu->clear();

    // "Add current channel" — live only when the window in front is a channel
    // that is not already saved.
    ChatWindow* window = activeWindow();
    const bool onChannel =
        window != nullptr && window->kind() == WindowKind::Channel;
    const QString current = onChannel ? window->target() : QString();
    const QStringList favourites = favouriteChannels();

    bool alreadySaved = false;
    for (const QString& channel : favourites) {
        if (!current.isEmpty() && key(channel) == key(current)) {
            alreadySaved = true;
            break;
        }
    }

    QAction* add = menu->addAction(
        current.isEmpty() ? tr("Add current channel")
                          : tr("Add %1 to favourites").arg(current));
    add->setEnabled(onChannel && !alreadySaved);
    connect(add, &QAction::triggered, this, &MainWindow::addCurrentToFavourites);

    menu->addSeparator();

    if (favourites.isEmpty()) {
        QAction* none = menu->addAction(tr("No favourites yet"));
        none->setEnabled(false);
        return;
    }

    // Each favourite joins on click — which is what a favourite is for.
    for (const QString& channel : favourites) {
        connect(menu->addAction(channel), &QAction::triggered, this,
                [this, channel]() {
                    if (!active_->session().registered()) {
                        appendTo(kStatusKey, LineKind::Error, QString(),
                                 tr("Not connected — connect before joining %1.")
                                     .arg(channel));
                        return;
                    }
                    active_->session().join(channel.toStdString());
                });
    }

    // Removal without a dialog: a submenu that takes one back off the list.
    menu->addSeparator();
    QMenu* remove = menu->addMenu(tr("Remove"));
    for (const QString& channel : favourites) {
        connect(remove->addAction(channel), &QAction::triggered, this,
                [this, channel]() {
                    QStringList kept;
                    for (const QString& existing : favouriteChannels()) {
                        if (key(existing) != key(channel)) {
                            kept.append(existing);
                        }
                    }
                    setFavouriteChannels(kept);
                });
    }
}

// --- self-update -----------------------------------------------------------

void MainWindow::checkForUpdate() {
    updateChecker_->check(updateManifestUrl());
}

void MainWindow::showUpdateMark(const UpdateInfo& info) {
    // A quiet mark: a triangle, the word, and the version it would bring. The
    // colour is the theme's link colour so it reads as something to click,
    // and the tooltip carries the detail the status line has no room for.
    statusUpdate_->setText(
        QStringLiteral("<a href=\"update\" style=\"color:%1;text-decoration:none\">"
                       "&#9650; %2</a>")
            .arg(theme_.link.name(), tr("Update %1").arg(kDisplayName)));
    // The apt index carries no git hash, so the build is usually empty now;
    // the dated version already identifies it, so only add the build when
    // there is one.
    const QString named = info.build.isEmpty()
                              ? QStringLiteral("%1 %2").arg(kDisplayName, info.version)
                              : QStringLiteral("%1 %2 (%3)")
                                    .arg(kDisplayName, info.version, info.build);
    statusUpdate_->setToolTip(
        tr("%1 is available. Click to download and install.").arg(named));
    statusUpdate_->show();
}

void MainWindow::startUpdateDownload() {
    if (!pendingUpdate_.url.isValid()) {
        return;
    }

    // Once the download starts the mark stops being a button: turning the
    // link off prevents a second click from starting a parallel download.
    statusUpdate_->setText(tr("&#9650; Downloading update…"));

    // A folder of our own, made fresh with a name nobody could have guessed.
    // The package is installed as root from here, and the user may take as
    // long as they like over the password prompt: in a shared /tmp under a
    // predictable name, anyone else on the machine could have put a file — or
    // a link — there first, or swapped it afterwards. Others may read the
    // folder (apt's unprivileged fetcher wants to), but only we can change it.
    QTemporaryDir updateDir(QDir(QDir::tempPath()).filePath(QStringLiteral("miracleirc-update-XXXXXX")));
    updateDir.setAutoRemove(false);  // removed once the install has finished
    if (!updateDir.isValid()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Could not make a folder to download the update into."));
        showUpdateMark(pendingUpdate_);
        return;
    }
    QFile::setPermissions(updateDir.path(),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                              QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                              QFileDevice::ReadOther | QFileDevice::ExeOther);
    const QString savedPath = updateDir.filePath(QStringLiteral("miracleirc-update.deb"));

    QNetworkRequest request(pendingUpdate_.url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply* reply = downloadNet_->get(request);

    connect(reply, &QNetworkReply::downloadProgress, this,
            &MainWindow::onUpdateDownloadProgress);
    connect(reply, &QNetworkReply::finished, this, [this, reply, savedPath]() {
        onUpdateDownloadFinished(reply, savedPath);
    });
}

void MainWindow::onUpdateDownloadProgress(qint64 received, qint64 total) {
    // The whole package is held in memory until its checksum is known, so a
    // download that outgrows any real package is stopped rather than awaited.
    constexpr qint64 kMaxUpdateBytes = 512LL * 1024 * 1024;
    const qint64 expected = pendingUpdate_.size > 0 ? pendingUpdate_.size : kMaxUpdateBytes;
    if (received > std::min(expected, kMaxUpdateBytes)) {
        if (auto* reply = qobject_cast<QNetworkReply*>(sender())) {
            reply->abort();
        }
        return;
    }
    if (total > 0) {
        statusUpdate_->setText(tr("&#9650; Downloading %1… %2%")
                                   .arg(kDisplayName)
                                   .arg(received * 100 / total));
    }
}

void MainWindow::onUpdateDownloadFinished(QNetworkReply* reply,
                                          const QString& savedPath) {
    reply->deleteLater();

    // Whatever stops the update from here on, the folder made for it goes.
    const auto abandon = [this, &savedPath](const QString& why) {
        QFile::remove(savedPath);
        QDir().rmdir(QFileInfo(savedPath).absolutePath());
        appendTo(kStatusKey, LineKind::Error, QString(), why);
        showUpdateMark(pendingUpdate_);  // restore the clickable mark to retry
    };

    if (reply->error() != QNetworkReply::NoError) {
        abandon(tr("Update download failed: %1").arg(reply->errorString()));
        return;
    }

    const QByteArray body = reply->readAll();

    // The index named a hash; a package that does not match it is not the
    // package we were promised, and is not installed. This is the one check
    // that stands between an update channel and running arbitrary bytes, so
    // it is never skipped: an offer without a hash does not get this far, and
    // would be refused here if it did.
    const QString got = QString::fromLatin1(
        QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
    if (pendingUpdate_.sha256.size() != 64 || got != pendingUpdate_.sha256) {
        abandon(tr("Update rejected: the download did not match its checksum."));
        return;
    }

    // NewOnly: the file must not exist yet. In a folder only we can write to
    // it cannot, so anything already there is a reason to stop.
    QFile file(savedPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        file.write(body) != body.size()) {
        abandon(tr("Could not write the downloaded update to %1.").arg(savedPath));
        return;
    }
    file.close();

    installUpdate(savedPath);
}

void MainWindow::installUpdate(const QString& debPath) {
    statusUpdate_->setText(tr("&#9650; Installing %1…").arg(kDisplayName));

    // The same road the ident page takes for a privileged step: pkexec, with
    // the command it will run shown to the user first.
    const QString command =
        QStringLiteral("apt-get install -y --reinstall %1").arg(debPath);
    appendTo(kStatusKey, LineKind::Server, QString(),
             tr("Installing: pkexec %1").arg(command));

    auto* process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this,
            [this, process, debPath](int code, QProcess::ExitStatus) {
                const QString output = QString::fromLocal8Bit(process->readAll());
                process->deleteLater();
                QFile::remove(debPath);
                QDir().rmdir(QFileInfo(debPath).absolutePath());
                if (code == 0) {
                    offerRestart();
                } else {
                    // 126/127 are pkexec's own "dismissed" and "not authorised".
                    appendTo(kStatusKey, LineKind::Error, QString(),
                             tr("Update install failed (exit %1). %2")
                                 .arg(code)
                                 .arg(output.trimmed()));
                    showUpdateMark(pendingUpdate_);
                }
            });
    connect(process, &QProcess::errorOccurred, this,
            [this, process, debPath](QProcess::ProcessError) {
                process->deleteLater();
                appendTo(kStatusKey, LineKind::Error, QString(),
                         tr("Could not run pkexec. The package is at %1; install it "
                            "yourself with: sudo apt install %1")
                             .arg(debPath));
                showUpdateMark(pendingUpdate_);
            });

    process->start(QStringLiteral("pkexec"),
                   {QStringLiteral("apt-get"), QStringLiteral("install"),
                    QStringLiteral("-y"), QStringLiteral("--reinstall"), debPath});
}

void MainWindow::offerRestart() {
    statusUpdate_->hide();

    // The one place a window is right: the user asked to be asked. Not asked
    // whether there is an update — that was a mark — but whether to restart
    // now that a new version is installed, which is a real either/or with
    // consequences for whatever they are in the middle of.
    const auto choice = QMessageBox::question(
        this, tr("%1 updated").arg(kDisplayName),
        tr("%1 %2 has been installed. Restart %1 now to run it?")
            .arg(kDisplayName, pendingUpdate_.version),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

    if (choice != QMessageBox::Yes) {
        return;  // they will get the new version next time they start it
    }

    // Relaunch the installed binary, then close. startDetached first, so that
    // a failure to spawn leaves the running client up rather than closing it
    // into nothing.
    const QString program = QCoreApplication::applicationFilePath();
    if (QProcess::startDetached(program, {})) {
        quitting_ = true;
        const std::string reason = defaultQuitMessage();
        for (const auto& server : servers_) {
            if (server->connection().isConnected()) {
                server->session().quit(reason);
            }
        }
        close();
    } else {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Could not restart automatically — quit and start %1 "
                    "again to run the new version.").arg(kDisplayName));
    }
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() != QEvent::ActivationChange || !isActiveWindow()) {
        return;
    }
    if (ChatWindow* window = activeWindow()) {
        window->clearActivity();
    }
}

void MainWindow::saveWindowPlacement() {
    QSettings settings;
    // saveGeometry carries the screen the window is on, not just its size, so
    // a second monitor is remembered too. Maximised and full-screen windows
    // are in there as well, along with the size to fall back to when they are
    // restored — which is why geometry() is not enough on its own.
    settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("window/state"), saveState());
}

void MainWindow::restoreWindowPlacement() {
    QSettings settings;
    const QByteArray geometry = settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (geometry.isEmpty()) {
        return;  // first run: the default size set above stands
    }
    restoreGeometry(geometry);
    restoreState(settings.value(QStringLiteral("window/state")).toByteArray());
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // Snapshot what is open before any of it is torn down, so the next launch
    // can dial the same networks and rejoin the same channels.
    sessionSaveTimer_->stop();
    saveOpenNetworks();
    saveWindowPlacement();
    if (scripts_ && !quitting_) {
        fireScript(active_, "EXIT", scriptContext(active_, kStatusKey));
    }
    saveScriptGlobals();

    // Every open network leaves cleanly, not just the active one: closing the
    // client should say goodbye on all of them.
    const std::string reason = defaultQuitMessage();
    for (const auto& server : servers_) {
        server->userQuit = true;  // closing: a pending reconnect must not fire
        if (server->connection().isConnected()) {
            if (!quitting_) {
                server->session().quit(reason);
            }
            // Whatever wrote the QUIT — here, or the command that asked to
            // close — it is still in the socket buffer; push it out before the
            // event loop that would have flushed it stops.
            server->connection().flush();
        }
    }
    quitting_ = true;
    event->accept();
    QApplication::quit();
}

}  // namespace miracle::gui
