// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QSplitter>
#include <QStatusBar>
#include <QSslCertificate>
#include <QSslError>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QSettings>
#include <QToolButton>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QTimer>

#include "miracle/gui/aboutdialog.h"
#include "miracle/gui/channellistdialog.h"
#include "miracle/gui/connectdialog.h"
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

QString qs(const std::string& text) {
    return QString::fromStdString(text);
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

}  // namespace

MainWindow::MainWindow(EventBus& bus, Session& session, net::Connection& connection,
                       QWidget* parent)
    : QMainWindow(parent),
      bus_(bus),
      session_(session),
      connection_(connection),
      theme_(Theme::dark()) {
    setWindowTitle(tr("MiracleIRC"));
    resize(1100, 720);

    mdi_ = new QMdiArea(this);
    mdi_->setViewMode(QMdiArea::SubWindowView);
    mdi_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdi_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    // Whenever a window becomes the active one — by clicking it, the tree, or
    // a keyboard switch — the edit box takes focus, so a switch always leaves
    // the caret where the user is about to type.
    connect(mdi_, &QMdiArea::subWindowActivated, this, [](QMdiSubWindow* sub) {
        if (sub == nullptr) {
            return;
        }
        if (auto* window = qobject_cast<ChatWindow*>(sub->widget())) {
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

    // An ordinary subscriber, at the default priority: ahead of the transport
    // so that the interface never sees something the transport has already
    // acted on, and behind where scripts will sit.
    token_ = bus_.observe([this](const Event& event) { onEvent(event); });

    connect(&connection_, &net::Connection::diagnostic, this, [this](const QString& text) {
        appendTo(kStatusKey, LineKind::Error, QString(), text);
    });

    connection_.setCertificateConfirmation(
        [this](const QString& host, const QList<QSslError>& errors,
               const QSslCertificate& certificate) {
            return confirmCertificate(host, errors, certificate);
        });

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

    // A few seconds after the window is up, off the critical path of getting
    // connected. Fire-and-forget; the answer arrives on a signal.
    QTimer::singleShot(4000, this, &MainWindow::checkForUpdate);

    // And once an hour thereafter, so a client left running for days still
    // learns about a new build without a restart. The check is silent unless
    // it finds something, and ignores a call while one is already in flight.
    auto* updateTimer = new QTimer(this);
    updateTimer->setInterval(60 * 60 * 1000);  // one hour
    connect(updateTimer, &QTimer::timeout, this, &MainWindow::checkForUpdate);
    updateTimer->start();

    // The theme chosen last time, restored. A --light/--mirc flag on the
    // command line still overrides this afterwards, in main().
    QSettings settings;
    if (settings.contains(QStringLiteral("theme"))) {
        applyThemeNamed(settings.value(QStringLiteral("theme")).toString());
    }

    // The last server we connected to, if there is one, so Connect can go
    // straight there.
    if (settings.contains(QStringLiteral("server/host"))) {
        lastHost_ = settings.value(QStringLiteral("server/host")).toString();
        lastPort_ = static_cast<std::uint16_t>(
            settings.value(QStringLiteral("server/port"), lastPort_).toUInt());
        lastUseTls_ = settings.value(QStringLiteral("server/tls"), lastUseTls_).toBool();
    }
}

MainWindow::~MainWindow() {
    bus_.unsubscribe(token_);
}

// --- construction ---------------------------------------------------------

void MainWindow::buildTree() {
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setIndentation(12);
    tree_->setRootIsDecorated(true);

    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        if (ChatWindow* window = findWindow(item->data(0, Qt::UserRole).toString())) {
            activateWindow(window);
        }
    });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (ChatWindow* window = findWindow(item->data(0, Qt::UserRole).toString())) {
            activateWindow(window);
        }
    });
}

void MainWindow::buildMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    connect(file->addAction(tr("&Connect...")), &QAction::triggered, this,
            [this]() { showConnectDialog(); });
    connect(file->addAction(tr("&Disconnect")), &QAction::triggered, this,
            [this]() { session_.quit(defaultQuitMessage()); });
    file->addSeparator();
    QAction* quit = file->addAction(tr("E&xit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    QAction* settings = view->addAction(tr("&Settings..."));
    settings->setShortcut(QKeySequence::Preferences);
    settings->setMenuRole(QAction::PreferencesRole);
    connect(settings, &QAction::triggered, this, [this]() {
        // Themes live on a tab in here now, not in this menu. The dialog opens
        // on the current theme and applies a new pick live behind itself.
        SettingsDialog dialog(this, themeName_);
        connect(&dialog, &SettingsDialog::themeChosen, this, &MainWindow::applyThemeNamed);
        dialog.exec();
    });

    QMenu* window = menuBar()->addMenu(tr("&Window"));
    connect(window->addAction(tr("&Tile")), &QAction::triggered, mdi_, &QMdiArea::tileSubWindows);
    connect(window->addAction(tr("&Cascade")), &QAction::triggered, mdi_,
            &QMdiArea::cascadeSubWindows);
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

void MainWindow::buildToolBar() {
    // mIRC's toolbar is icons, not words, and this is the near end of it:
    // Connect, Options, the channel list, and Favourites. Icons only, with
    // the name in the tooltip — the same bargain mIRC strikes.
    auto* bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(22, 22));

    // Connect / Disconnect — one action wearing whichever face fits the
    // moment. updateConnectAction sets its icon, text and tooltip.
    connectAction_ = bar->addAction(toolIcon(QStringLiteral("connect")),
                                    tr("Connect"));
    connect(connectAction_, &QAction::triggered, this, &MainWindow::toggleConnection);
    updateConnectAction();

    bar->addSeparator();

    QAction* options = bar->addAction(toolIcon(QStringLiteral("options")),
                                      tr("Options"));
    options->setToolTip(tr("Options"));
    connect(options, &QAction::triggered, this, [this]() {
        SettingsDialog dialog(this);
        dialog.exec();
    });

    QAction* channels = bar->addAction(toolIcon(QStringLiteral("channels")),
                                       tr("Channel List"));
    channels->setToolTip(tr("Channel list (/list)"));
    connect(channels, &QAction::triggered, this, &MainWindow::requestChannelList);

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
    const bool live = connection_.isConnected();
    connectAction_->setIcon(toolIcon(live ? QStringLiteral("disconnect")
                                          : QStringLiteral("connect")));
    connectAction_->setText(live ? tr("Disconnect") : tr("Connect"));
    connectAction_->setToolTip(live ? tr("Disconnect from the server")
                                    : tr("Connect to a server"));
}

void MainWindow::toggleConnection() {
    if (connection_.isConnected()) {
        // A user-initiated quit, so the window stays open afterwards — this is
        // not the app closing, only the link dropping.
        session_.quit(defaultQuitMessage());
        connection_.disconnectFromServer();
    } else {
        // The Connect dialog, prefilled with the last server so it is still
        // one click to reconnect.
        showConnectDialog();
    }
}

void MainWindow::requestChannelList() {
    if (!session_.registered()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Not connected — /list needs a server."));
        return;
    }
    if (channelList_ == nullptr) {
        channelList_ = new ChannelListDialog(this);
        connect(channelList_, &ChannelListDialog::joinRequested, this,
                [this](const QString& channel) { session_.join(channel.toStdString()); });
    }
    // While this window is open, the LIST reply fills it instead of the status
    // window (see showListNumeric).
    channelList_->beginList();
    channelList_->show();
    channelList_->raise();
    channelList_->activateWindow();
    session_.sendCommand("LIST", {});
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
    updateStatusBar();
}

Theme MainWindow::themeByName(const QString& name) {
    if (name == QStringLiteral("light")) {
        return Theme::light();
    }
    if (name == QStringLiteral("mirc")) {
        return Theme::mirc();
    }
    return Theme::dark();
}

void MainWindow::applyThemeNamed(const QString& name) {
    themeName_ = name;
    QSettings().setValue(QStringLiteral("theme"), name);
    setTheme(themeByName(name));
}

void MainWindow::setTheme(Theme theme) {
    theme_ = std::move(theme);
    for (ChatWindow* window : windows_) {
        window->setTheme(theme_);
    }

    QPalette palette = tree_->palette();
    palette.setColor(QPalette::Base, theme_.background);
    palette.setColor(QPalette::Text, theme_.foreground);
    tree_->setPalette(palette);
    tree_->setFont(theme_.font);

    mdi_->setBackground(QBrush(theme_.background.darker(115)));
    refreshTree();
}

// --- windows --------------------------------------------------------------

QString MainWindow::key(const QString& target) const {
    return qs(fold(target.toStdString(), session_.network().caseMapping()));
}

ChatWindow* MainWindow::statusWindow() {
    if (ChatWindow* existing = windows_.value(kStatusKey, nullptr)) {
        return existing;
    }
    return openWindow(kStatusKey, WindowKind::Status);
}

ChatWindow* MainWindow::findWindow(const QString& target) const {
    return windows_.value(target.isEmpty() ? kStatusKey : key(target), nullptr);
}

ChatWindow* MainWindow::openWindow(const QString& target, WindowKind kind) {
    const QString mapKey = target.isEmpty() ? kStatusKey : key(target);
    if (ChatWindow* existing = windows_.value(mapKey, nullptr)) {
        return existing;
    }

    auto* window = new ChatWindow(kind, target, this);
    window->setTheme(theme_);
    window->chatView()->setChannelTypes(qs(std::string(session_.network().isupport().chanTypes())));

    connect(window, &ChatWindow::inputSubmitted, this, &MainWindow::handleInput);
    connect(window, &ChatWindow::activityChanged, this, &MainWindow::refreshTree);
    connect(window, &ChatWindow::linkActivated, this,
            [](const QString& url) { QDesktopServices::openUrl(QUrl(url)); });
    connect(window, &ChatWindow::queryRequested, this, [this](const QString& nick) {
        activateWindow(openWindow(nick, WindowKind::Query));
    });
    connect(window, &ChatWindow::whoisRequested, this, [this, window](const QString& nick) {
        runWhois(window->target(), nick);
    });

    QMdiSubWindow* sub = mdi_->addSubWindow(window);
    sub->setWindowTitle(kind == WindowKind::Status
                            ? tr("Status")
                            : target);
    sub->setAttribute(Qt::WA_DeleteOnClose, false);
    sub->resize(760, 480);
    // Maximised, as mIRC does. With a window tree to switch between them,
    // cascaded children mostly get in each other's way — and a cascade
    // quickly places them partly outside the frame, which is worse than
    // giving each one the whole area.
    sub->showMaximized();

    windows_.insert(mapKey, window);
    subWindows_.insert(mapKey, sub);
    refreshTree();
    return window;
}

void MainWindow::closeWindow(const QString& target) {
    const QString mapKey = target.isEmpty() ? kStatusKey : key(target);
    if (mapKey == kStatusKey) {
        return;  // The status window is where unrouted output goes; never close it.
    }
    if (QMdiSubWindow* sub = subWindows_.take(mapKey)) {
        mdi_->removeSubWindow(sub);
        sub->deleteLater();
    }
    if (ChatWindow* window = windows_.take(mapKey)) {
        window->deleteLater();
    }
    refreshTree();
}

void MainWindow::activateWindow(ChatWindow* window) {
    if (window == nullptr) {
        return;
    }
    const QString mapKey = window->target().isEmpty() ? kStatusKey : key(window->target());
    if (QMdiSubWindow* sub = subWindows_.value(mapKey, nullptr)) {
        // Restore only from minimised. An unconditional showNormal() here
        // would un-maximise every window the moment it was activated, which
        // silently undid the maximised default.
        if (sub->isMinimized()) {
            sub->showNormal();
        }
        mdi_->setActiveSubWindow(sub);
    }
    window->setUnread(false);
    window->focusInput();
    refreshTree();
}

ChatWindow* MainWindow::activeWindow() const {
    QMdiSubWindow* sub = mdi_->activeSubWindow();
    return sub != nullptr ? qobject_cast<ChatWindow*>(sub->widget()) : nullptr;
}

// --- output ---------------------------------------------------------------

void MainWindow::appendTo(const QString& target, LineKind kind, const QString& source,
                      const QString& text, const QString& prefixes) {
    ChatWindow* window = findWindow(target);
    if (window == nullptr) {
        // Anything with nowhere to go lands in the status window rather than
        // disappearing. A client that drops output is a client you cannot
        // debug from the inside.
        window = statusWindow();
    }

    ChatLine line;
    line.timestamp = QDateTime::currentDateTime();
    line.kind = kind;
    line.source = source;
    line.prefixes = prefixes;
    line.body = formatted(text);
    window->appendLine(std::move(line));

    if (window != activeWindow()) {
        const bool mention =
            kind == LineKind::Message &&
            text.contains(qs(session_.network().myNick()), Qt::CaseInsensitive);
        window->setUnread(true, mention);
    }
}

void MainWindow::appendToAll(const std::vector<std::string>& targets, LineKind kind,
                                const QString& source, const QString& text) {
    if (targets.empty()) {
        return;
    }
    for (const std::string& target : targets) {
        appendTo(qs(target), kind, source, text);
    }
}

void MainWindow::refreshUsers(const QString& channel) {
    ChatWindow* window = findWindow(channel);
    if (window == nullptr) {
        return;
    }
    const Channel* model = session_.network().channel(channel.toStdString());
    if (model != nullptr) {
        window->setUsers(model->users(), session_.network().isupport().prefixes());
    }
}

// --- events ---------------------------------------------------------------

void MainWindow::onEvent(const Event& event) {
    using namespace miracle::ev;

    // Visited rather than tested with a chain of get_if, so that every branch
    // shares one binding and the compiler checks the alternatives are all
    // accounted for.
    std::visit(
        [this](const auto& e) {
            using T = std::decay_t<decltype(e)>;

            if constexpr (std::is_same_v<T, Connecting>) {
                appendTo(kStatusKey, LineKind::Server, QString(),
                     tr("Connecting to %1:%2%3")
                         .arg(qs(e.host))
                         .arg(e.port)
                         .arg(e.tls ? tr(" (TLS)") : QString()));

            } else if constexpr (std::is_same_v<T, Connected>) {
                appendTo(kStatusKey, LineKind::Server, QString(), tr("Connected."));

            } else if constexpr (std::is_same_v<T, Registered>) {
                appendTo(kStatusKey, LineKind::Server, QString(),
                     tr("Registered as %1.").arg(qs(e.nick)));
                for (const QString& channel : pendingJoins_) {
                    session_.join(channel.toStdString());
                }
                pendingJoins_.clear();
                updateStatusBar();

            } else if constexpr (std::is_same_v<T, Disconnected>) {
                appendTo(kStatusKey, LineKind::Error, QString(),
                     tr("Disconnected: %1").arg(qs(e.reason)));
                updateStatusBar();
                refreshTree();

            } else if constexpr (std::is_same_v<T, ChannelMessage>) {
                QString prefixes;
                if (const Channel* channel = session_.network().channel(e.channel)) {
                    if (const User* user =
                            channel->findUser(e.from.nick, session_.network().caseMapping())) {
                        const char highest =
                            session_.network().isupport().prefixes().highest(user->prefixes);
                        if (highest != '\0') {
                            prefixes = QChar::fromLatin1(highest);
                        }
                    }
                }
                appendTo(qs(e.channel), e.action ? LineKind::Action : LineKind::Message,
                     qs(e.from.nick), qs(e.text), prefixes);

            } else if constexpr (std::is_same_v<T, PrivateMessage>) {
                // A private message with no window yet opens one — that is
                // what a query is, and burying it in the status window loses
                // conversations.
                const QString from = qs(e.from.nick);
                if (findWindow(from) == nullptr) {
                    openWindow(from, WindowKind::Query);
                }
                appendTo(from, e.action ? LineKind::Action : LineKind::Message, from, qs(e.text));

            } else if constexpr (std::is_same_v<T, NoticeMessage>) {
                const QString target =
                    session_.network().isChannel(e.target) ? qs(e.target) : kStatusKey;
                appendTo(target, LineKind::Notice, qs(e.from.nick), qs(e.text));

            } else if constexpr (std::is_same_v<T, Joined>) {
                if (e.self) {
                    // Our own arrival: a datestamp is more use than our own
                    // nick and host, which we already know.
                    activateWindow(openWindow(qs(e.channel), WindowKind::Channel));
                    appendTo(qs(e.channel), LineKind::Join, QString(),
                         tr("Joined %1 at %2")
                             .arg(qs(e.channel),
                                  QDateTime::currentDateTime().toString(
                                      QStringLiteral("yyyy-MM-dd HH:mm"))));
                } else {
                    // Someone else: their nick is the news; the user@host is
                    // noise on the join line and stays out of it.
                    appendTo(qs(e.channel), LineKind::Join, QString(),
                         tr("%1 has joined %2").arg(qs(e.who.nick), qs(e.channel)));
                }
                refreshUsers(qs(e.channel));

            } else if constexpr (std::is_same_v<T, Parted>) {
                appendTo(qs(e.channel), LineKind::Part, QString(),
                     e.reason.empty()
                         ? tr("%1 has left %2").arg(qs(e.who.nick), qs(e.channel))
                         : tr("%1 has left %2 (%3)")
                               .arg(qs(e.who.nick), qs(e.channel), qs(e.reason)));
                if (e.self) {
                    closeWindow(qs(e.channel));
                } else {
                    refreshUsers(qs(e.channel));
                }

            } else if constexpr (std::is_same_v<T, Kicked>) {
                appendTo(qs(e.channel), LineKind::Kick, QString(),
                     tr("%1 was kicked by %2 (%3)")
                         .arg(qs(e.who), qs(e.by.nick), qs(e.reason)));
                if (e.self) {
                    closeWindow(qs(e.channel));
                } else {
                    refreshUsers(qs(e.channel));
                }

            } else if constexpr (std::is_same_v<T, Quit>) {
                appendToAll(e.channels, LineKind::Quit, QString(),
                               e.reason.empty()
                                   ? tr("%1 has quit").arg(qs(e.who.nick))
                                   : tr("%1 has quit (%2)")
                                         .arg(qs(e.who.nick), qs(e.reason)));
                for (const std::string& channel : e.channels) {
                    refreshUsers(qs(channel));
                }

            } else if constexpr (std::is_same_v<T, NickChanged>) {
                const QString text =
                    e.self ? tr("You are now known as %1").arg(qs(e.to))
                           : tr("%1 is now known as %2").arg(qs(e.from), qs(e.to));
                for (const Channel& channel : session_.network().channels()) {
                    if (channel.hasUser(e.to, session_.network().caseMapping())) {
                        appendTo(qs(channel.name()), LineKind::NickChange, QString(), text);
                        refreshUsers(qs(channel.name()));
                    }
                }
                if (e.self) {
                    updateStatusBar();
                }

            } else if constexpr (std::is_same_v<T, TopicChanged>) {
                if (ChatWindow* window = findWindow(qs(e.channel))) {
                    window->setTopic(qs(e.topic));
                }
                appendTo(qs(e.channel), LineKind::Topic, QString(),
                     e.who.empty() ? tr("Topic: %1").arg(qs(e.topic))
                                   : tr("%1 changed the topic to: %2")
                                         .arg(qs(e.who.nick), qs(e.topic)));

            } else if constexpr (std::is_same_v<T, ModesChanged>) {
                QString args;
                for (const std::string& arg : e.args) {
                    args += QLatin1Char(' ') + qs(arg);
                }
                appendTo(qs(e.target), LineKind::Mode, QString(),
                     tr("%1 sets mode %2%3")
                         .arg(e.who.empty() ? tr("server") : qs(e.who.nick), qs(e.modes),
                              args));
                refreshUsers(qs(e.target));

            } else if constexpr (std::is_same_v<T, NamesComplete>) {
                refreshUsers(qs(e.channel));

            } else if constexpr (std::is_same_v<T, Numeric>) {
                QStringList params;
                params.reserve(static_cast<qsizetype>(e.params.size()));
                for (const std::string& param : e.params) {
                    params.append(qs(param));
                }
                if (showWhoisNumeric(e.code, qs(e.text), params)) {
                    return;
                }
                if (showListNumeric(e.code, qs(e.text), params)) {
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
                            appendTo(kStatusKey, LineKind::Server, QString(), qs(e.text));
                        }
                        break;
                }

            } else if constexpr (std::is_same_v<T, CapabilitiesChanged>) {
                // Worth showing: which capabilities are in force changes what
                // the server sends, so it changes what the client can be
                // expected to display.
                if (e.enabled.empty()) {
                    appendTo(kStatusKey, LineKind::Server, QString(),
                             tr("No capabilities in force."));
                } else {
                    QStringList names;
                    names.reserve(static_cast<qsizetype>(e.enabled.size()));
                    for (const std::string& name : e.enabled) {
                        names.append(qs(name));
                    }
                    appendTo(kStatusKey, LineKind::Server, QString(),
                             tr("Capabilities: %1").arg(names.join(QStringLiteral(", "))));
                }

            } else if constexpr (std::is_same_v<T, ServerError>) {
                appendTo(kStatusKey, LineKind::Error, QString(), qs(e.text));
            }
            // RawIn and RawOut are deliberately not displayed here; the
            // headless client is where the wire form belongs.
        },
        event);
}

// --- input ----------------------------------------------------------------

void MainWindow::handleInput(const QString& target, const QString& text) {
    if (text.isEmpty()) {
        return;
    }

    if (!text.startsWith(QLatin1Char('/'))) {
        if (target.isEmpty()) {
            appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
            return;
        }
        session_.privmsg(target.toStdString(), text.toStdString());
        appendTo(target, LineKind::OwnMessage, qs(session_.network().myNick()), text);
        return;
    }

    // "//text" escapes a leading slash, for the rare line that starts with one.
    if (text.startsWith(QStringLiteral("//"))) {
        const QString body = text.mid(1);
        session_.privmsg(target.toStdString(), body.toStdString());
        appendTo(target, LineKind::OwnMessage, qs(session_.network().myNick()), body);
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

        {"server connect", "/server <host>[:port] [port] [-plain] [-insecure]",
         "connect; -plain drops TLS, -insecure trusts the certificate unasked",
         &MainWindow::cmdServer},
        {"clear", "/clear", "empty this window's scrollback", &MainWindow::cmdClear},
        {"close", "/close", "close this window", &MainWindow::cmdClose},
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

void MainWindow::runCommand(const QString& target, const QString& name, const QString& rest) {
    for (const CommandSpec& spec : commandTable()) {
        for (const QString& alias :
             QString::fromLatin1(spec.names).split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            if (alias == name) {
                (this->*spec.run)(target, rest);
                return;
            }
        }
    }
    appendTo(target, LineKind::Error, QString(), tr("Unknown command: /%1").arg(name));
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
    appendTo(target, LineKind::Error, QString(), tr("Bad arguments to /%1").arg(name));
}

QString MainWindow::channelFor(const QString& target, QString& rest, const QString& name) {
    const auto [head, tail] = firstWord(rest);
    if (!head.isEmpty() && session_.network().isChannel(head.toStdString())) {
        rest = tail;
        return head;
    }
    if (!target.isEmpty() && session_.network().isChannel(target.toStdString())) {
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
    session_.join(channels.toStdString(), key.toStdString());
}

void MainWindow::cmdPart(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("part"));
    if (channel.isEmpty()) {
        return;
    }
    session_.part(channel.toStdString(), remainder.toStdString());
}

void MainWindow::cmdPartAll(const QString& target, const QString& rest) {
    const auto& channels = session_.network().channels();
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
        session_.part(channel, rest.toStdString());
    }
}

void MainWindow::cmdHop(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("hop"));
    if (channel.isEmpty()) {
        return;
    }
    session_.part(channel.toStdString(), remainder.toStdString());
    session_.join(channel.toStdString());
}

// --- talking ---------------------------------------------------------------

void MainWindow::cmdMsg(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("msg"));
        return;
    }
    session_.privmsg(to.toStdString(), body.toStdString());
    if (findWindow(to) == nullptr && !session_.network().isChannel(to.toStdString())) {
        openWindow(to, WindowKind::Query);
    }
    appendTo(to, LineKind::OwnMessage, qs(session_.network().myNick()), body);
}

void MainWindow::cmdNotice(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("notice"));
        return;
    }
    session_.notice(to.toStdString(), body.toStdString());
    appendTo(to, LineKind::Notice, qs(session_.network().myNick()), body);
}

void MainWindow::cmdSay(const QString& target, const QString& rest) {
    if (target.isEmpty()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
        return;
    }
    session_.privmsg(target.toStdString(), rest.toStdString());
    appendTo(target, LineKind::OwnMessage, qs(session_.network().myNick()), rest);
}

void MainWindow::cmdMe(const QString& target, const QString& rest) {
    if (target.isEmpty()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("No target for this window — try /join #channel"));
        return;
    }
    session_.action(target.toStdString(), rest.toStdString());
    appendTo(target, LineKind::Action, qs(session_.network().myNick()), rest);
}

void MainWindow::cmdDescribe(const QString& target, const QString& rest) {
    const auto [to, body] = firstWord(rest);
    if (to.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("describe"));
        return;
    }
    session_.action(to.toStdString(), body.toStdString());
    appendTo(to, LineKind::Action, qs(session_.network().myNick()), body);
}

void MainWindow::cmdAmsg(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("amsg"));
        return;
    }
    if (session_.network().channels().empty()) {
        appendTo(target, LineKind::Error, QString(), tr("You are not on any channel."));
        return;
    }
    for (const Channel& channel : session_.network().channels()) {
        session_.privmsg(channel.name(), rest.toStdString());
        appendTo(qs(channel.name()), LineKind::OwnMessage, qs(session_.network().myNick()),
                 rest);
    }
}

void MainWindow::cmdAme(const QString& target, const QString& rest) {
    if (rest.trimmed().isEmpty()) {
        usageError(target, QStringLiteral("ame"));
        return;
    }
    if (session_.network().channels().empty()) {
        appendTo(target, LineKind::Error, QString(), tr("You are not on any channel."));
        return;
    }
    for (const Channel& channel : session_.network().channels()) {
        session_.action(channel.name(), rest.toStdString());
        appendTo(qs(channel.name()), LineKind::Action, qs(session_.network().myNick()), rest);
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
        session_.privmsg(nick.toStdString(), body.toStdString());
        appendTo(nick, LineKind::OwnMessage, qs(session_.network().myNick()), body);
    }
}

// --- who you are -----------------------------------------------------------

void MainWindow::cmdNick(const QString& target, const QString& rest) {
    const QString nick = rest.trimmed();
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("nick"));
        return;
    }
    session_.sendCommand("NICK", {nick.toStdString()});
}

void MainWindow::cmdAway(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    // An AWAY with no reason is how the protocol spells "back", which is why
    // /back below is the same command with nothing in it.
    if (rest.trimmed().isEmpty()) {
        session_.sendCommand("AWAY", {});
    } else {
        session_.sendCommand("AWAY", {rest.toStdString()}, true);
    }
}

void MainWindow::cmdBack(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    Q_UNUSED(rest);
    session_.sendCommand("AWAY", {});
}

// --- channels --------------------------------------------------------------

void MainWindow::cmdTopic(const QString& target, const QString& rest) {
    QString remainder = rest;
    const QString channel = channelFor(target, remainder, QStringLiteral("topic"));
    if (channel.isEmpty()) {
        return;
    }
    if (remainder.isEmpty()) {
        session_.sendCommand("TOPIC", {channel.toStdString()});
    } else {
        session_.sendCommand("TOPIC", {channel.toStdString(), remainder.toStdString()}, true);
    }
}

void MainWindow::cmdNames(const QString& target, const QString& rest) {
    const QString channel = rest.trimmed().isEmpty() ? target : rest.trimmed();
    if (channel.isEmpty()) {
        usageError(target, QStringLiteral("names"));
        return;
    }
    session_.sendCommand("NAMES", {channel.toStdString()});
}

void MainWindow::cmdList(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    if (rest.trimmed().isEmpty()) {
        session_.sendCommand("LIST", {});
        return;
    }
    session_.sendCommand("LIST", {rest.trimmed().toStdString()});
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
    session_.sendCommand("INVITE", {nick.toStdString(), channel.toStdString()});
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
        session_.sendCommand("KICK", {channel.toStdString(), nick.toStdString()});
    } else {
        session_.sendCommand("KICK",
                             {channel.toStdString(), nick.toStdString(), reason.toStdString()},
                             true);
    }
}

void MainWindow::cmdMode(const QString& target, const QString& rest) {
    QString remainder = rest.trimmed();
    if (remainder.isEmpty()) {
        // Bare /mode in a channel window asks what the modes are, which is the
        // question a bare /mode is usually meant to be.
        if (!target.isEmpty() && session_.network().isChannel(target.toStdString())) {
            session_.sendCommand("MODE", {target.toStdString()});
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
    session_.sendCommand("MODE", params);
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
    const int batch = std::max(1, session_.network().isupport().number("MODES", 3));
    for (int start = 0; start < nicks.size(); start += batch) {
        const QStringList slice = nicks.mid(start, batch);
        std::vector<std::string> params;
        params.push_back(channel.toStdString());
        params.push_back((add ? "+" : "-") + std::string(slice.size(), mode));
        for (const QString& nick : slice) {
            params.push_back(nick.toStdString());
        }
        session_.sendCommand("MODE", params);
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

void MainWindow::cmdWhowas(const QString& target, const QString& rest) {
    const QString nick = rest.trimmed();
    if (nick.isEmpty()) {
        usageError(target, QStringLiteral("whowas"));
        return;
    }
    session_.sendCommand("WHOWAS", {nick.toStdString()});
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
    session_.privmsg(to.toStdString(), "\x01" + body.toStdString() + "\x01");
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
    session_.privmsg(nick.toStdString(), "\x01PING " + stamp.toStdString() + "\x01");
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
    session_.send(parsed.message);
}

void MainWindow::cmdDisconnect(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    if (!connection_.isConnected()) {
        appendTo(target, LineKind::Error, QString(), tr("Not connected."));
        return;
    }
    connection_.disconnectFromServer();
}

void MainWindow::cmdQuit(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    quitting_ = true;
    session_.quit(rest.isEmpty() ? defaultQuitMessage() : rest.toStdString());
    close();
}

void MainWindow::runWhois(const QString& target, const QString& nick) {
    if (nick.trimmed().isEmpty()) {
        appendTo(target, LineKind::Error, QString(), tr("Usage: /whois <nick>"));
        return;
    }
    whoisTarget_ = target;
    whoisOutstanding_ = true;
    session_.sendCommand("WHOIS", {nick.trimmed().toStdString()});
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

bool MainWindow::showWhoisNumeric(int code, const QString& text, const QStringList& params) {
    // params[0] is always our own nick; params[1] is who was asked about.
    const QString nick = params.value(1);

    // While a WHOIS is in flight the replies belong to the window it was
    // asked from. Outside one they are unsolicited — a server volunteering
    // something — and belong where the rest of the server's chatter goes.
    // appendTo falls back to the status window on its own if that window has
    // been closed in the meantime.
    const QString where = whoisOutstanding_ ? whoisTarget_ : kStatusKey;
    const auto line = [&](const QString& body) {
        appendTo(where, LineKind::Server, QString(), body);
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
            appendTo(where, LineKind::Error, QString(), tr("%1: %2").arg(nick, text));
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

    QString host = words.first();
    int port = -1;
    bool useTls = true;
    bool allowInvalid = false;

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

    for (const QString& word : words.mid(1)) {
        bool ok = false;
        const int number = word.toInt(&ok);
        if (ok) {
            port = number;
        } else if (word == QStringLiteral("-plain") || word == QStringLiteral("-notls")) {
            useTls = false;
        } else if (word == QStringLiteral("-insecure")) {
            allowInvalid = true;
        } else {
            appendTo(target, LineKind::Error, QString(),
                     tr("Usage: /server <host>[:port] [port] [-plain] [-insecure]"));
            return;
        }
    }

    if (port < 0) {
        port = useTls ? 6697 : 6667;  // the conventional TLS and plain IRC ports
    }
    if (port < 1 || port > 65535) {
        appendTo(target, LineKind::Error, QString(), tr("Port out of range: %1").arg(port));
        return;
    }
    if (host.isEmpty()) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Usage: /server <host>[:port] [port] [-plain] [-insecure]"));
        return;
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
}

// --- chrome ---------------------------------------------------------------

void MainWindow::refreshTree() {
    tree_->clear();

    networkItem_ = new QTreeWidgetItem(tree_);
    networkItem_->setText(0, qs(std::string(session_.network().name())).isEmpty()
                                 ? tr("(not connected)")
                                 : qs(std::string(session_.network().name())));
    networkItem_->setData(0, Qt::UserRole, kStatusKey);
    networkItem_->setExpanded(true);

    QFont bold = tree_->font();
    bold.setBold(true);

    for (auto it = windows_.constBegin(); it != windows_.constEnd(); ++it) {
        ChatWindow* window = it.value();
        if (window->target().isEmpty()) {
            continue;
        }
        auto* item = new QTreeWidgetItem(networkItem_);
        item->setText(0, window->target());
        item->setData(0, Qt::UserRole, window->target());
        // Unread traffic goes bold; being mentioned goes bold and coloured,
        // because that is the one a user must not miss.
        if (window->hasHighlight()) {
            item->setFont(0, bold);
            item->setForeground(0, theme_.error);
        } else if (window->hasUnread()) {
            item->setFont(0, bold);
            item->setForeground(0, theme_.join);
        }
    }
    tree_->sortItems(0, Qt::AscendingOrder);
}

void MainWindow::updateStatusBar() {
    const QString nick = qs(session_.network().myNick());
    statusNick_->setText(nick.isEmpty() ? tr("no nick") : nick);
    statusServer_->setText(session_.registered() ? qs(std::string(session_.network().name()))
                                                 : tr("offline"));
    statusLag_->setText(QString());
    setWindowTitle(nick.isEmpty() ? tr("MiracleIRC")
                                  : tr("MiracleIRC — %1").arg(nick));
    updateConnectAction();
}

void MainWindow::autoJoin(const QString& channel) {
    pendingJoins_.append(channel);
}

void MainWindow::connectToServer(const QString& host, std::uint16_t port, bool useTls,
                                 bool allowInvalidCertificates) {
    lastHost_ = host;
    lastPort_ = port;
    lastUseTls_ = useTls;

    // Remembered across runs: the next launch's Connect goes straight here
    // without asking again. Only host, port and TLS — never the "trust an
    // invalid certificate" decision, which must be made afresh each time.
    QSettings settings;
    settings.setValue(QStringLiteral("server/host"), host);
    settings.setValue(QStringLiteral("server/port"), port);
    settings.setValue(QStringLiteral("server/tls"), useTls);

    connection_.setAllowInvalidCertificates(allowInvalidCertificates);
    connection_.connectToServer(host, port, useTls);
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
    box.setText(tr("The certificate offered by %1 could not be verified.").arg(host));
    box.setInformativeText(reasons.join(QLatin1Char('\n')) + QLatin1Char('\n') +
                           tr("\nTrusting it means the connection is encrypted but the "
                              "server's identity is unconfirmed."));
    box.setDetailedText(details.join(QLatin1Char('\n')));

    QPushButton* trust = box.addButton(tr("Trust"), QMessageBox::AcceptRole);
    QPushButton* reject = box.addButton(tr("Don't trust"), QMessageBox::RejectRole);
    // Refusing is the default: an accidental Return must not accept a
    // certificate the user has not read.
    box.setDefaultButton(reject);
    box.setEscapeButton(reject);
    box.exec();

    if (box.clickedButton() != trust) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Certificate for %1 not trusted.").arg(host));
        return false;
    }

    trustedCertificates_.insert(key);
    appendTo(kStatusKey, LineKind::Server, QString(),
             tr("Trusting the certificate for %1 (SHA-256 %2) for this session.")
                 .arg(host, digest));
    return true;
}

void MainWindow::showConnectDialog() {
    ConnectDialog dialog(this);

    // Prefill the identity from what the session is set to, overlaid by
    // whatever the dialog saved last time; and the server from the last one
    // connected to, with the recent list in the drop-down.
    QSettings settings;
    const SessionConfig& cfg = session_.config();
    const QString altDefault =
        cfg.alternativeNicks.empty() ? QString() : qs(cfg.alternativeNicks.front());
    dialog.setIdentity(
        settings.value(QStringLiteral("identity/nick"), qs(cfg.nick)).toString(),
        settings.value(QStringLiteral("identity/alt"), altDefault).toString(),
        settings.value(QStringLiteral("identity/name"), qs(cfg.realName)).toString(),
        settings.value(QStringLiteral("identity/user"), qs(cfg.user)).toString());
    dialog.setServerHistory(settings.value(QStringLiteral("server/history")).toStringList());
    dialog.setServer(lastHost_, lastPort_, lastUseTls_);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    // Apply the chosen identity to the session before any connection opens,
    // and remember it for next time.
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
    session_.setConfig(next);

    settings.setValue(QStringLiteral("identity/nick"), dialog.nick());
    settings.setValue(QStringLiteral("identity/alt"), dialog.alternative());
    settings.setValue(QStringLiteral("identity/name"), dialog.realName());
    settings.setValue(QStringLiteral("identity/user"), dialog.user());

    // OK keeps the identity; Connect also opens the connection.
    if (dialog.shouldConnect() && !dialog.host().isEmpty()) {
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
                    if (!session_.registered()) {
                        appendTo(kStatusKey, LineKind::Error, QString(),
                                 tr("Not connected — connect before joining %1.")
                                     .arg(channel));
                        return;
                    }
                    session_.join(channel.toStdString());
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

    const QString savedPath =
        QDir(QDir::tempPath()).filePath(pendingUpdate_.url.fileName().isEmpty()
                                            ? QStringLiteral("miracleirc-update.deb")
                                            : pendingUpdate_.url.fileName());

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
    if (total > 0) {
        statusUpdate_->setText(tr("&#9650; Downloading %1… %2%")
                                   .arg(kDisplayName)
                                   .arg(received * 100 / total));
    }
}

void MainWindow::onUpdateDownloadFinished(QNetworkReply* reply,
                                          const QString& savedPath) {
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Update download failed: %1").arg(reply->errorString()));
        showUpdateMark(pendingUpdate_);  // restore the clickable mark to retry
        return;
    }

    const QByteArray body = reply->readAll();

    // The manifest named a hash; a package that does not match it is not the
    // package we were promised, and is not installed. This is the one check
    // that stands between an update channel and running arbitrary bytes.
    if (!pendingUpdate_.sha256.isEmpty()) {
        const QString got = QString::fromLatin1(
            QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
        if (got != pendingUpdate_.sha256) {
            appendTo(kStatusKey, LineKind::Error, QString(),
                     tr("Update rejected: the download did not match its checksum."));
            showUpdateMark(pendingUpdate_);
            return;
        }
    }

    QFile file(savedPath);
    if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size()) {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Could not write the downloaded update to %1.").arg(savedPath));
        showUpdateMark(pendingUpdate_);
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
        if (connection_.isConnected()) {
            session_.quit(defaultQuitMessage());
        }
        close();
    } else {
        appendTo(kStatusKey, LineKind::Error, QString(),
                 tr("Could not restart automatically — quit and start %1 "
                    "again to run the new version.").arg(kDisplayName));
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!quitting_ && connection_.isConnected()) {
        quitting_ = true;
        session_.quit(defaultQuitMessage());
    }
    // Whether the QUIT was written just above or by the command that asked to
    // close, it is still sitting in the socket buffer; push it out before the
    // event loop that would have flushed it stops.
    connection_.flush();
    event->accept();
    QApplication::quit();
}

}  // namespace miracle::gui
