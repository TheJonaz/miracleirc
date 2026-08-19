// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/gui/mainwindow.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QInputDialog>
#include <QLabel>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>

#include "mircale/net/connection.h"
#include "mircale/parser.h"

namespace mircale::gui {
namespace {

/// The key the status window is filed under. Empty, because it is the window
/// that owns everything with no target of its own.
const QString kStatusKey = QString();

FormattedText formatted(const QString& text) {
    return parseFormatting(text.toStdString());
}

QString qs(const std::string& text) {
    return QString::fromStdString(text);
}

}  // namespace

MainWindow::MainWindow(EventBus& bus, Session& session, net::Connection& connection,
                       QWidget* parent)
    : QMainWindow(parent),
      bus_(bus),
      session_(session),
      connection_(connection),
      theme_(Theme::dark()) {
    setWindowTitle(tr("MircaleIRC"));
    resize(1100, 720);

    mdi_ = new QMdiArea(this);
    mdi_->setViewMode(QMdiArea::SubWindowView);
    mdi_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdi_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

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

    // Created eagerly: there must always be somewhere for unrouted output to
    // land, including the very first connection diagnostic.
    static_cast<void>(statusWindow());
    setTheme(theme_);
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
    connect(file->addAction(tr("&Connect...")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString host = QInputDialog::getText(this, tr("Connect"), tr("Server:"),
                                                   QLineEdit::Normal,
                                                   QStringLiteral("irc.libera.chat"), &ok);
        if (ok && !host.isEmpty()) {
            connectToServer(host, 6697, true);
        }
    });
    connect(file->addAction(tr("&Disconnect")), &QAction::triggered, this,
            [this]() { session_.quit("MircaleIRC"); });
    file->addSeparator();
    QAction* quit = file->addAction(tr("E&xit"));
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    connect(view->addAction(tr("&Dark Theme")), &QAction::triggered, this,
            [this]() { setTheme(Theme::dark()); });
    connect(view->addAction(tr("&Light Theme")), &QAction::triggered, this,
            [this]() { setTheme(Theme::light()); });

    QMenu* window = menuBar()->addMenu(tr("&Window"));
    connect(window->addAction(tr("&Tile")), &QAction::triggered, mdi_, &QMdiArea::tileSubWindows);
    connect(window->addAction(tr("&Cascade")), &QAction::triggered, mdi_,
            &QMdiArea::cascadeSubWindows);
    window->addSeparator();
    QAction* next = window->addAction(tr("&Next"));
    next->setShortcut(QKeySequence::NextChild);
    connect(next, &QAction::triggered, mdi_, &QMdiArea::activateNextSubWindow);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    connect(help->addAction(tr("&Commands")), &QAction::triggered, this, [this]() {
        appendTo(kStatusKey, LineKind::Server, QString(),
             tr("/join /part /msg /me /nick /topic /names /quit /raw /clear /close /connect"));
    });
}

void MainWindow::buildToolBar() {
    auto* bar = addToolBar(tr("Main"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);

    connect(bar->addAction(tr("Join")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString channel =
            QInputDialog::getText(this, tr("Join"), tr("Channel:"), QLineEdit::Normal,
                                  QStringLiteral("#"), &ok);
        if (ok && !channel.isEmpty()) {
            session_.join(channel.toStdString());
        }
    });
    connect(bar->addAction(tr("Part")), &QAction::triggered, this, [this]() {
        if (ChatWindow* window = activeWindow();
            window != nullptr && window->kind() == WindowKind::Channel) {
            session_.part(window->target().toStdString());
        }
    });
}

void MainWindow::buildStatusBar() {
    statusNick_ = new QLabel(this);
    statusServer_ = new QLabel(this);
    statusLag_ = new QLabel(this);
    statusBar()->addPermanentWidget(statusServer_);
    statusBar()->addPermanentWidget(statusNick_);
    statusBar()->addPermanentWidget(statusLag_);
    updateStatusBar();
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
    connect(window, &ChatWindow::whoisRequested, this, [this](const QString& nick) {
        session_.sendCommand("WHOIS", {nick.toStdString()});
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
    using namespace mircale::ev;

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
                    activateWindow(openWindow(qs(e.channel), WindowKind::Channel));
                }
                appendTo(qs(e.channel), LineKind::Join, QString(),
                     tr("%1 (%2@%3) has joined %4")
                         .arg(qs(e.who.nick), qs(e.who.user), qs(e.who.host), qs(e.channel)));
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

void MainWindow::runCommand(const QString& target, const QString& name, const QString& rest) {
    if (name == QStringLiteral("join") || name == QStringLiteral("j")) {
        if (!rest.isEmpty()) {
            session_.join(rest.toStdString());
        }
    } else if (name == QStringLiteral("part")) {
        const QString channel = rest.isEmpty() ? target : rest;
        if (!channel.isEmpty()) {
            session_.part(channel.toStdString());
        }
    } else if (name == QStringLiteral("msg") || name == QStringLiteral("m")) {
        const int split = rest.indexOf(QLatin1Char(' '));
        if (split < 0) {
            appendTo(target, LineKind::Error, QString(), tr("Usage: /msg <target> <text>"));
            return;
        }
        const QString to = rest.left(split);
        const QString body = rest.mid(split + 1);
        session_.privmsg(to.toStdString(), body.toStdString());
        if (findWindow(to) == nullptr && !session_.network().isChannel(to.toStdString())) {
            openWindow(to, WindowKind::Query);
        }
        appendTo(to, LineKind::OwnMessage, qs(session_.network().myNick()), body);
    } else if (name == QStringLiteral("me")) {
        if (!target.isEmpty()) {
            session_.action(target.toStdString(), rest.toStdString());
            appendTo(target, LineKind::Action, qs(session_.network().myNick()), rest);
        }
    } else if (name == QStringLiteral("nick")) {
        session_.sendCommand("NICK", {rest.toStdString()});
    } else if (name == QStringLiteral("topic")) {
        if (rest.isEmpty()) {
            session_.sendCommand("TOPIC", {target.toStdString()});
        } else {
            session_.sendCommand("TOPIC", {target.toStdString(), rest.toStdString()}, true);
        }
    } else if (name == QStringLiteral("names")) {
        session_.sendCommand("NAMES", {(rest.isEmpty() ? target : rest).toStdString()});
    } else if (name == QStringLiteral("whois")) {
        session_.sendCommand("WHOIS", {rest.toStdString()});
    } else if (name == QStringLiteral("query")) {
        if (!rest.isEmpty()) {
            activateWindow(openWindow(rest, WindowKind::Query));
        }
    } else if (name == QStringLiteral("clear")) {
        if (ChatWindow* window = findWindow(target)) {
            window->chatView()->clear();
        }
    } else if (name == QStringLiteral("close")) {
        closeWindow(target);
    } else if (name == QStringLiteral("connect") || name == QStringLiteral("server")) {
        if (!rest.isEmpty()) {
            connectToServer(rest, 6697, true);
        }
    } else if (name == QStringLiteral("quit")) {
        quitting_ = true;
        session_.quit(rest.isEmpty() ? "MircaleIRC" : rest.toStdString());
        close();
    } else if (name == QStringLiteral("raw")) {
        const ParseResult parsed = parse(rest.toStdString());
        if (!parsed.ok()) {
            appendTo(target, LineKind::Error, QString(),
                 tr("Unparseable: %1").arg(qs(std::string(describe(parsed.error)))));
            return;
        }
        session_.send(parsed.message);
    } else {
        appendTo(target, LineKind::Error, QString(), tr("Unknown command: /%1").arg(name));
    }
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
    setWindowTitle(nick.isEmpty() ? tr("MircaleIRC")
                                  : tr("MircaleIRC — %1").arg(nick));
}

void MainWindow::autoJoin(const QString& channel) {
    pendingJoins_.append(channel);
}

void MainWindow::connectToServer(const QString& host, std::uint16_t port, bool useTls) {
    connection_.connectToServer(host, port, useTls);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!quitting_ && connection_.isConnected()) {
        quitting_ = true;
        session_.quit("MircaleIRC");
    }
    event->accept();
    QApplication::quit();
}

}  // namespace mircale::gui
