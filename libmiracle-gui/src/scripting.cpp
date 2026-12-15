// SPDX-License-Identifier: GPL-3.0-or-later

// The script engine inside the window: loading scripts, firing their events,
// and answering what they ask of the client. The engine itself, and the
// language, are libmiracle's (miracle/script.h); this is where it meets
// networks and windows.

#include "miracle/gui/mainwindow.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <chrono>

#include "miracle/casemap.h"
#include "miracle/gui/scripteditor.h"
#include "miracle/version.h"

namespace miracle::gui {

namespace {

QString qs(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

std::string ss(const QString& text) {
    return text.toStdString();
}

std::pair<QString, QString> firstWord(const QString& text) {
    const QString trimmed = text.trimmed();
    const int space = trimmed.indexOf(QLatin1Char(' '));
    if (space < 0) {
        return {trimmed, QString()};
    }
    return {trimmed.left(space), trimmed.mid(space + 1).trimmed()};
}

/// Drops leading switches such as -rs, which mIRC's /load and /unload take.
QString withoutSwitches(QString text) {
    text = text.trimmed();
    while (text.startsWith(QLatin1Char('-'))) {
        const int space = text.indexOf(QLatin1Char(' '));
        text = space < 0 ? QString() : text.mid(space + 1).trimmed();
    }
    return text;
}

/// The name of the script the typed /alias and /on lines make.
constexpr const char* kTypedScript = "typed";

/// A body typed with /alias or /on, as script: commands are separated by
/// " | ", and a part without a leading / is said to the window, as it always
/// was for typed aliases.
QString typedBody(const QString& body) {
    QStringList parts;
    for (QString part : QString(body).replace(QLatin1Char('\n'), QStringLiteral(" | "))
                            .split(QStringLiteral(" | "), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        if (part.isEmpty()) {
            continue;
        }
        parts << (part.startsWith(QLatin1Char('/')) ? part : QStringLiteral("say ") + part);
    }
    return parts.join(QStringLiteral(" | "));
}

constexpr qint64 kMaxScriptBytes = 4 * 1024 * 1024;

}  // namespace

// --- set-up ------------------------------------------------------------------

QString MainWindow::scriptsDir() {
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + QStringLiteral("/scripts");
    QDir().mkpath(dir);
    return dir;
}

QString MainWindow::scriptPath(const QString& typed) {
    QString name = typed.trimmed();
    if (name.startsWith(QStringLiteral("~/"))) {
        name = QDir::homePath() + name.mid(1);
    }
    QFileInfo info(name);
    if (!info.isAbsolute()) {
        info = QFileInfo(QDir(scriptsDir()).filePath(name));
    }
    if (!info.exists() && info.suffix().isEmpty()) {
        info = QFileInfo(info.filePath() + QStringLiteral(".mrc"));
    }
    return info.absoluteFilePath();
}

namespace {

/// What the engine calls a script: its name when it lives in the scripts
/// folder, which is what errors and /scripts show, or its whole path.
std::string engineName(const QString& path, const QString& folder) {
    const QFileInfo info(path);
    if (QDir(folder).absolutePath() == info.absolutePath()) {
        return info.fileName().toStdString();
    }
    return info.absoluteFilePath().toStdString();
}

}  // namespace

void MainWindow::initScripting() {
    if (scripts_) {
        return;
    }
    scripts_ = std::make_unique<script::Engine>(static_cast<script::Host&>(*this));

    scriptTimer_ = new QTimer(this);
    scriptTimer_->setSingleShot(true);
    connect(scriptTimer_, &QTimer::timeout, this, [this]() {
        scripts_->runTimers(std::chrono::steady_clock::now());
        scheduleScriptTimers();
    });
    globalsSaveTimer_ = new QTimer(this);
    globalsSaveTimer_->setSingleShot(true);
    globalsSaveTimer_->setInterval(1000);
    connect(globalsSaveTimer_, &QTimer::timeout, this, &MainWindow::saveScriptGlobals);

    QFile variables(QDir(scriptsDir()).filePath(QStringLiteral("variables.ini")));
    if (variables.open(QIODevice::ReadOnly)) {
        scripts_->setGlobals(script::Engine::parseGlobals(variables.read(kMaxScriptBytes).toStdString()));
    }

    loadTypedScript();
    const QStringList remembered = QSettings().value(QStringLiteral("scripts/loaded")).toStringList();
    for (const QString& path : remembered) {
        loadScriptFile(path, QString(), false);
    }
    rememberLoadedScripts();
    fireScript(active_, "START", scriptContext(active_, QString()));
}

script::Engine::LoadResult MainWindow::loadTypedScript() {
    // The /alias and /on lines from the settings, as one script.
    QSettings settings;
    QString source;
    settings.beginGroup(QStringLiteral("aliases"));
    for (const QString& name : settings.childKeys()) {
        source += QStringLiteral("alias %1 %2\n").arg(name, typedBody(settings.value(name).toString()));
    }
    settings.endGroup();
    for (const QString& entry : settings.value(QStringLiteral("scripts/onText")).toStringList()) {
        const int sep = entry.indexOf(QLatin1Char('\x1f'));
        if (sep <= 0 || entry.left(sep).contains(QLatin1Char(':'))) {
            continue;  // a match with a colon cannot be written as a handler
        }
        source += QStringLiteral("on *:TEXT:%1:*:%2\n").arg(entry.left(sep), typedBody(entry.mid(sep + 1)));
    }
    if (source.isEmpty()) {
        scripts_->unload(kTypedScript);
        return {};
    }
    return scripts_->load(kTypedScript, ss(source));
}

bool MainWindow::loadScriptFile(const QString& path, const QString& target, bool announce) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Cannot read script %1: %2").arg(path, file.errorString()));
        return false;
    }
    if (file.size() > kMaxScriptBytes) {
        appendTo(target, LineKind::Error, QString(), tr("Script %1 is too large.").arg(path));
        return false;
    }
    const std::string name = engineName(path, scriptsDir());
    const auto result = scripts_->load(name, file.readAll().toStdString());
    for (const std::string& problem : result.errors) {
        appendTo(target, result.ok ? LineKind::Server : LineKind::Error, QString(),
                 QStringLiteral("* ") + qs(problem));
    }
    if (!result.ok) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Script %1 was not loaded.").arg(qs(name)));
        return false;
    }
    if (announce) {
        appendTo(target, LineKind::Server, QString(),
                 tr("Loaded script %1: %2 alias(es), %3 event(s).")
                     .arg(qs(name))
                     .arg(result.aliases)
                     .arg(result.handlers));
    }
    script::Context context = scriptContext(active_, target);
    scripts_->fire("LOAD", context, {}, name);
    scheduleScriptTimers();
    return true;
}

void MainWindow::rememberLoadedScripts() {
    QStringList paths;
    const QDir folder(scriptsDir());
    for (const std::string& name : scripts_->scripts()) {
        if (name == kTypedScript) {
            continue;
        }
        const QString n = qs(name);
        paths << (QFileInfo(n).isAbsolute() ? n : folder.filePath(n));
    }
    QSettings().setValue(QStringLiteral("scripts/loaded"), paths);
}

void MainWindow::saveScriptGlobals() {
    if (!scripts_) {
        return;
    }
    QSaveFile file(QDir(scriptsDir()).filePath(QStringLiteral("variables.ini")));
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    // Variables can hold anything a script was told; they are yours alone.
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QByteArray::fromStdString(script::Engine::formatGlobals(scripts_->globals())));
    file.commit();
}

void MainWindow::scheduleScriptTimers() {
    if (!scripts_ || scriptTimer_ == nullptr) {
        return;
    }
    const auto next = scripts_->nextTimer();
    if (!next) {
        scriptTimer_->stop();
        return;
    }
    const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(
        *next - std::chrono::steady_clock::now());
    scriptTimer_->start(static_cast<int>(std::max<long long>(0, wait.count())));
}

// --- firing events --------------------------------------------------------------

script::Context MainWindow::scriptContext(ServerConnection* server, const QString& window) const {
    script::Context context;
    context.connection = reinterpret_cast<std::uintptr_t>(server);
    context.window = ss(window);
    if (server != nullptr && server->session().network().isChannel(context.window)) {
        context.chan = context.window;
    }
    return context;
}

ServerConnection* MainWindow::serverFor(const script::Context& context) const {
    for (const auto& server : servers_) {
        if (reinterpret_cast<std::uintptr_t>(server.get()) == context.connection) {
            return server.get();
        }
    }
    return nullptr;
}

bool MainWindow::fireScript(ServerConnection* server, const char* event, script::Context context,
                            const QString& text) {
    if (!scripts_) {
        return false;
    }
    context.connection = reinterpret_cast<std::uintptr_t>(server);
    const bool halted = scripts_->fire(event, context, ss(text));
    scheduleScriptTimers();
    return halted;
}

bool MainWindow::fireModeScripts(ServerConnection* server, const ev::ModesChanged& change) {
    const Network& network = server->session().network();
    if (!network.isChannel(change.target)) {
        return false;
    }
    script::Context base = scriptContext(server, qs(change.target));
    base.chan = change.target;
    base.nick = change.who.nick;
    base.address = change.who.user.empty() ? std::string() : change.who.user + "@" + change.who.host;

    bool halted = false;
    script::Context whole = base;
    whole.args.push_back(change.modes);
    whole.args.insert(whole.args.end(), change.args.begin(), change.args.end());
    std::string text = change.modes;
    for (const std::string& arg : change.args) {
        text += " " + arg;
    }
    halted = fireScript(server, "MODE", whole, qs(text)) || halted;

    // One event per op and voice given or taken, as mIRC has them.
    const PrefixMap& prefixes = network.isupport().prefixes();
    const ChanModes& modes = network.isupport().chanModes();
    bool adding = true;
    std::size_t next = 0;
    for (const char c : change.modes) {
        if (c == '+' || c == '-') {
            adding = c == '+';
            continue;
        }
        if (prefixes.isMode(c)) {
            const std::string who = next < change.args.size() ? change.args[next] : std::string();
            ++next;
            const char* event = c == 'o' ? (adding ? "OP" : "DEOP")
                                : c == 'v' ? (adding ? "VOICE" : "DEVOICE")
                                           : nullptr;
            if (event != nullptr && !who.empty()) {
                script::Context one = base;
                one.extra[c == 'o' ? "opnick" : "vnick"] = who;
                one.args = {who};
                halted = fireScript(server, event, one) || halted;
            }
        } else if (modes.takesParam(c, adding)) {
            ++next;
        }
    }
    return halted;
}

// --- the commands -------------------------------------------------------------------

void MainWindow::cmdAlias(const QString& target, const QString& rest) {
    const auto [name, body] = firstWord(rest);
    QSettings settings;
    if (name.isEmpty()) {
        settings.beginGroup(QStringLiteral("aliases"));
        const QStringList names = settings.childKeys();
        if (names.isEmpty()) {
            appendTo(target, LineKind::Server, QString(), tr("No aliases typed in. Script files have their own: /scripts."));
            return;
        }
        appendTo(target, LineKind::Server, QString(), tr("Aliases:"));
        for (const QString& n : names) {
            appendTo(target, LineKind::Server, QString(),
                     QStringLiteral("  /%1 = %2").arg(n, settings.value(n).toString()));
        }
        return;
    }
    if (body.isEmpty()) {
        usageError(target, QStringLiteral("alias"));
        return;
    }
    const QString key = name.toLower().remove(QLatin1Char('/'));
    settings.beginGroup(QStringLiteral("aliases"));
    const QVariant before = settings.value(key);
    settings.setValue(key, body);
    settings.endGroup();
    const auto result = loadTypedScript();
    if (!result.ok) {
        // Put it back as it was: one bad line must not take the others down.
        settings.beginGroup(QStringLiteral("aliases"));
        if (before.isValid()) {
            settings.setValue(key, before);
        } else {
            settings.remove(key);
        }
        settings.endGroup();
        loadTypedScript();
        for (const std::string& problem : result.errors) {
            appendTo(target, LineKind::Error, QString(), qs(problem));
        }
        return;
    }
    appendTo(target, LineKind::Server, QString(), tr("Alias /%1 defined.").arg(key));
}

void MainWindow::cmdUnalias(const QString& target, const QString& rest) {
    const QString key = rest.trimmed().toLower().remove(QLatin1Char('/'));
    if (key.isEmpty()) {
        usageError(target, QStringLiteral("unalias"));
        return;
    }
    QSettings settings;
    settings.beginGroup(QStringLiteral("aliases"));
    if (!settings.contains(key)) {
        appendTo(target, LineKind::Error, QString(), tr("No such alias: /%1").arg(key));
        return;
    }
    settings.remove(key);
    settings.endGroup();
    loadTypedScript();
    appendTo(target, LineKind::Server, QString(), tr("Alias /%1 removed.").arg(key));
}

void MainWindow::cmdOn(const QString& target, const QString& rest) {
    // /on TEXT <match> <command>: the one event that can be typed in. Script
    // files (/scriptedit) have every event.
    const auto [event, remainder] = firstWord(rest);
    if (event.compare(QStringLiteral("text"), Qt::CaseInsensitive) != 0) {
        appendTo(target, LineKind::Error, QString(),
                 tr("Typed in, only \"/on TEXT <match> <command>\" works. Every other event "
                    "goes in a script: Alt+R."));
        return;
    }
    const auto [match, body] = firstWord(remainder);
    if (match.isEmpty() || body.isEmpty()) {
        usageError(target, QStringLiteral("on"));
        return;
    }
    if (match.contains(QLatin1Char(':'))) {
        appendTo(target, LineKind::Error, QString(), tr("A match cannot contain a colon."));
        return;
    }
    QSettings settings;
    const QStringList before = settings.value(QStringLiteral("scripts/onText")).toStringList();
    QStringList stored = before;
    stored.append(match + QLatin1Char('\x1f') + body);  // unit separator, safe in neither field
    settings.setValue(QStringLiteral("scripts/onText"), stored);
    const auto result = loadTypedScript();
    if (!result.ok) {
        settings.setValue(QStringLiteral("scripts/onText"), before);
        loadTypedScript();
        for (const std::string& problem : result.errors) {
            appendTo(target, LineKind::Error, QString(), qs(problem));
        }
        return;
    }
    appendTo(target, LineKind::Server, QString(), tr("on TEXT %1 added.").arg(match));
}

void MainWindow::cmdScripts(const QString& target, const QString& rest) {
    Q_UNUSED(rest);
    if (!scripts_) {
        return;
    }
    QStringList files;
    for (const std::string& name : scripts_->scripts()) {
        files << qs(name);
    }
    appendTo(target, LineKind::Server, QString(),
             files.isEmpty() ? tr("No scripts loaded. Alt+R opens the script editor; /load <file> loads one.")
                             : tr("Scripts: %1").arg(files.join(QStringLiteral(", "))));
    for (const std::string& alias : scripts_->describeAliases()) {
        appendTo(target, LineKind::Server, QString(), QStringLiteral("  alias ") + qs(alias));
    }
    for (const std::string& handler : scripts_->describeHandlers()) {
        appendTo(target, LineKind::Server, QString(), QStringLiteral("  ") + qs(handler));
    }
    appendTo(target, LineKind::Server, QString(), tr("Scripts folder: %1").arg(scriptsDir()));
}

void MainWindow::cmdLoad(const QString& target, const QString& rest) {
    const QString typed = withoutSwitches(rest);
    if (typed.isEmpty() || !scripts_) {
        usageError(target, QStringLiteral("load"));
        return;
    }
    const QString path = scriptPath(typed);
    if (!QFileInfo::exists(path)) {
        appendTo(target, LineKind::Error, QString(), tr("No script at %1").arg(path));
        return;
    }
    if (loadScriptFile(path, target, true)) {
        rememberLoadedScripts();
    }
}

void MainWindow::cmdUnload(const QString& target, const QString& rest) {
    const QString typed = withoutSwitches(rest);
    if (typed.isEmpty() || !scripts_) {
        usageError(target, QStringLiteral("unload"));
        return;
    }
    const std::string name = engineName(scriptPath(typed), scriptsDir());
    if (!scripts_->isLoaded(name)) {
        appendTo(target, LineKind::Error, QString(), tr("%1 is not loaded.").arg(qs(name)));
        return;
    }
    scripts_->fire("UNLOAD", scriptContext(active_, target), {}, name);
    scripts_->unload(name);
    rememberLoadedScripts();
    appendTo(target, LineKind::Server, QString(), tr("Unloaded script %1.").arg(qs(name)));
}

void MainWindow::cmdReload(const QString& target, const QString& rest) {
    if (!scripts_) {
        return;
    }
    const QString typed = withoutSwitches(rest);
    QStringList paths;
    if (!typed.isEmpty()) {
        paths << scriptPath(typed);
    } else {
        paths = QSettings().value(QStringLiteral("scripts/loaded")).toStringList();
        loadTypedScript();
    }
    for (const QString& path : paths) {
        loadScriptFile(path, target, true);
    }
    rememberLoadedScripts();
}

void MainWindow::cmdScriptEditor(const QString& target, const QString& rest) {
    Q_UNUSED(target);
    if (!scripts_) {
        return;
    }
    auto* editor = qobject_cast<ScriptEditor*>(scriptEditor_.data());
    if (editor == nullptr) {
        ScriptEditor::Actions actions;
        actions.isLoaded = [this](const QString& path) {
            return scripts_->isLoaded(engineName(path, scriptsDir()));
        };
        actions.load = [this](const QString& path) {
            QStringList problems;
            const QString status = QString();
            if (!loadScriptFile(path, status, true)) {
                // What went wrong, for the editor too, read back from a
                // second load: it changes nothing, since it fails the same.
                QFile file(path);
                if (file.open(QIODevice::ReadOnly)) {
                    script::Engine probe(static_cast<script::Host&>(*this));
                    for (const std::string& e : probe.load(engineName(path, scriptsDir()),
                                                           file.readAll().toStdString())
                                                    .errors) {
                        problems << qs(e);
                    }
                }
                if (problems.isEmpty()) {
                    problems << tr("Not loaded; see the status window.");
                }
            }
            rememberLoadedScripts();
            return problems;
        };
        actions.unload = [this](const QString& path) {
            cmdUnload(QString(), path);
        };
        editor = new ScriptEditor(scriptsDir(), std::move(actions), this);
        scriptEditor_ = editor;
    }
    if (!rest.trimmed().isEmpty()) {
        editor->openScript(scriptPath(rest.trimmed()));
    }
    editor->show();
    editor->raise();
    editor->activateWindow();
}

// --- what scripts ask of the client ----------------------------------------------------

bool MainWindow::command(std::string_view name, std::string_view args, const script::Context& context) {
    ServerConnection* server = serverFor(context);
    if (server == nullptr) {
        server = active_;
    }
    // The command acts on the script's network. If it chose another one —
    // /server opens a new network and fronts it — that choice stands.
    ServerConnection* previous = active_;
    active_ = server;
    const bool known = runBuiltin(qs(context.window), qs(name), qs(args));
    if (active_ == server && ownsServer(previous)) {
        active_ = previous;
    }
    return known;
}

void MainWindow::echo(std::string_view window, std::string_view text, const script::Context& context) {
    ServerConnection* server = serverFor(context);
    if (server == nullptr) {
        server = active_;
    }
    QString where = qs(context.window);
    if (window == "-s") {
        where = QString();
    } else if (window == "-a") {
        server = active_;
        const ChatWindow* front = activeWindow();
        where = front == nullptr ? QString() : front->target();
    } else if (!window.empty()) {
        where = qs(window);
    }
    appendTo(server, where, LineKind::Server, QString(), qs(text));
}

std::optional<std::string> MainWindow::identifier(std::string_view name,
                                                  const std::vector<std::string>& args,
                                                  const script::Context& context) {
    ServerConnection* server = serverFor(context);
    if (server == nullptr) {
        server = active_;
    }
    const Network& network = server->session().network();
    const auto number = [&](std::size_t i, long long fallback) {
        bool ok = false;
        const long long n = i < args.size() ? QString::fromStdString(args[i]).toLongLong(&ok) : fallback;
        return ok ? n : fallback;
    };
    if (name == "me") {
        return std::string(network.myNick());
    }
    if (name == "server") {
        return ss(server->host);
    }
    if (name == "port") {
        return std::to_string(server->port);
    }
    if (name == "network") {
        return std::string(network.name());
    }
    if (name == "status") {
        return server->connection().isConnected() ? std::string("connected") : std::string("disconnected");
    }
    if (name == "active") {
        const ChatWindow* front = activeWindow();
        return front == nullptr || front->target().isEmpty() ? std::string("Status Window")
                                                             : ss(front->target());
    }
    if (name == "version") {
        return std::string(kVersion);
    }
    if (name == "scriptdir" || name == "mircdir") {
        return ss(scriptsDir() + QLatin1Char('/'));
    }
    if (name == "chan" && !args.empty()) {
        // $chan(N): the Nth channel we are on; $chan(0) how many.
        const long long n = number(0, -1);
        const auto& channels = network.channels();
        if (n == 0) {
            return std::to_string(channels.size());
        }
        if (n >= 1 && static_cast<std::size_t>(n) <= channels.size()) {
            return channels[static_cast<std::size_t>(n - 1)].name();
        }
        return std::string();
    }
    if ((name == "nick" || name == "topic") && !args.empty()) {
        const Channel* channel = network.channel(args[0]);
        if (channel == nullptr) {
            return std::string();
        }
        if (name == "topic") {
            return channel->topic();
        }
        // $nick(#chan,N): the Nth person there; $nick(#chan,0) how many.
        const long long n = number(1, -1);
        const auto& users = channel->users();
        if (n == 0) {
            return std::to_string(users.size());
        }
        if (n >= 1 && static_cast<std::size_t>(n) <= users.size()) {
            return users[static_cast<std::size_t>(n - 1)].nick;
        }
        return std::string();
    }
    return std::nullopt;
}

std::optional<bool> MainWindow::condition(std::string_view op, std::string_view left,
                                          std::string_view right, const script::Context& context) {
    ServerConnection* server = serverFor(context);
    if (server == nullptr) {
        server = active_;
    }
    const Network& network = server->session().network();
    if (op == "ischan") {
        return network.channel(left) != nullptr;
    }
    if (op != "ison" && op != "isop" && op != "ishop" && op != "isvoice" && op != "isreg") {
        return std::nullopt;
    }
    const Channel* channel = network.channel(right);
    if (channel == nullptr) {
        return false;
    }
    const User* user = channel->findUser(left, network.caseMapping());
    if (user == nullptr) {
        return false;
    }
    if (op == "ison") {
        return true;
    }
    if (op == "isreg") {
        return user->prefixes.empty();
    }
    const PrefixMap& prefixes = network.isupport().prefixes();
    const char mode = op == "isop" ? 'o' : op == "ishop" ? 'h' : 'v';
    const char prefix = prefixes.prefixForMode(mode);
    if (prefix == '\0') {
        return false;
    }
    if (op == "isop") {
        // Owners and admins (~ and &) outrank ops and count as ops, as they
        // do everywhere else in the client.
        const int rank = prefixes.rank(prefix);
        return std::any_of(user->prefixes.begin(), user->prefixes.end(),
                           [&](char held) { return prefixes.isPrefix(held) && prefixes.rank(held) <= rank; });
    }
    return user->prefixes.find(prefix) != std::string::npos;
}

void MainWindow::error(std::string_view text, const script::Context& context) {
    ServerConnection* server = serverFor(context);
    if (server == nullptr) {
        server = active_;
    }
    appendTo(server, QString(), LineKind::Error, QString(), QStringLiteral("* ") + qs(text));
}

void MainWindow::globalsChanged() {
    if (globalsSaveTimer_ != nullptr && !globalsSaveTimer_->isActive()) {
        globalsSaveTimer_->start();
    }
}

}  // namespace miracle::gui
