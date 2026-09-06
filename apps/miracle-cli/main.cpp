// SPDX-License-Identifier: GPL-3.0-or-later

// A headless IRC client.
//
// It exists to prove the F1 core works against real servers, and to be the
// thing you reach for when something misbehaves later: no widgets in the way,
// every line of protocol visible, and raw commands typeable straight onto the
// wire. It stays in the tree after the GUI lands.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTextStream>

#include <unistd.h>

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "miracle/eventbus.h"
#include "miracle/net/connection.h"
#include "miracle/parser.h"
#include "miracle/session.h"
#include "miracle/version.h"

namespace {

/// ANSI colouring, skipped when stdout is not a terminal so that piping to a
/// file produces clean text.
class Palette {
public:
    explicit Palette(bool enabled) : enabled_(enabled) {}

    [[nodiscard]] std::string dim(std::string_view text) const { return wrap("2", text); }
    [[nodiscard]] std::string red(std::string_view text) const { return wrap("31", text); }
    [[nodiscard]] std::string green(std::string_view text) const { return wrap("32", text); }
    [[nodiscard]] std::string yellow(std::string_view text) const { return wrap("33", text); }
    [[nodiscard]] std::string cyan(std::string_view text) const { return wrap("36", text); }

private:
    [[nodiscard]] std::string wrap(std::string_view code, std::string_view text) const {
        if (!enabled_) {
            return std::string(text);
        }
        return "\033[" + std::string(code) + 'm' + std::string(text) + "\033[0m";
    }

    bool enabled_;
};

void print(const std::string& line) {
    std::cout << line << '\n';
    std::cout.flush();
}

/// Renders one event for the terminal. Everything the session publishes is
/// shown; --raw additionally shows the unparsed protocol on both sides.
void render(const miracle::Event& event, const Palette& palette, bool showRaw) {
    using namespace miracle::ev;

    if (const auto* raw = std::get_if<RawIn>(&event)) {
        if (showRaw) {
            print(palette.dim("<< " + serialize(raw->message)));
        }
        return;
    }
    if (const auto* raw = std::get_if<RawOut>(&event)) {
        if (showRaw) {
            print(palette.dim(">> " + serialize(raw->message)));
        }
        return;
    }

    if (std::holds_alternative<Numeric>(event)) {
        // Numerics are noisy and mostly already covered by the typed events;
        // they show up under --raw when they are actually wanted.
        return;
    }

    const std::string text = describe(event);

    if (std::holds_alternative<ChannelMessage>(event) ||
        std::holds_alternative<PrivateMessage>(event)) {
        print(text);
    } else if (std::holds_alternative<ServerError>(event) ||
               std::holds_alternative<Disconnected>(event)) {
        print(palette.red(text));
    } else if (std::holds_alternative<Registered>(event) ||
               std::holds_alternative<Connected>(event)) {
        print(palette.green(text));
    } else if (std::holds_alternative<NoticeMessage>(event)) {
        print(palette.yellow(text));
    } else {
        print(palette.cyan(text));
    }
}

/// Turns a typed line into action. A leading '/' is a command; anything else
/// is a message to the current target.
void handleInput(const std::string& line, miracle::Session& session, std::string& target,
                 const Palette& palette) {
    if (line.empty()) {
        return;
    }

    if (line.front() != '/') {
        if (target.empty()) {
            print(palette.red("no target — use /join #channel or /msg <nick> <text>"));
            return;
        }
        session.privmsg(target, line);
        print("<" + session.network().myNick() + "> " + line);
        return;
    }

    const std::size_t space = line.find(' ');
    const std::string command = line.substr(1, space == std::string::npos ? space : space - 1);
    const std::string rest = space == std::string::npos ? "" : line.substr(space + 1);

    if (command == "join" || command == "j") {
        session.join(rest);
        target = rest;
    } else if (command == "part") {
        session.part(rest.empty() ? target : rest);
        if (rest.empty() || rest == target) {
            target.clear();
        }
    } else if (command == "msg" || command == "m") {
        const std::size_t split = rest.find(' ');
        if (split == std::string::npos) {
            print(palette.red("usage: /msg <target> <text>"));
            return;
        }
        session.privmsg(rest.substr(0, split), rest.substr(split + 1));
    } else if (command == "me") {
        session.action(target, rest);
    } else if (command == "nick") {
        session.sendCommand("NICK", {rest});
    } else if (command == "target" || command == "t") {
        target = rest;
        print(palette.cyan("target is now " + (target.empty() ? "(none)" : target)));
    } else if (command == "names") {
        const miracle::Channel* channel = session.network().channel(target);
        if (channel == nullptr) {
            print(palette.red("not in " + target));
            return;
        }
        std::string out = target + " (" + std::to_string(channel->userCount()) + "):";
        for (const miracle::User& user : channel->users()) {
            out += ' ' + user.prefixes + user.nick;
        }
        print(palette.cyan(out));
    } else if (command == "quit") {
        session.quit(rest.empty() ? "MiracleIRC" : rest);
        QCoreApplication::quit();
    } else if (command == "raw") {
        // Straight onto the wire, unmodified. The reason this client exists.
        const miracle::ParseResult parsed = miracle::parse(rest);
        if (!parsed.ok()) {
            print(palette.red("unparseable: " + std::string(miracle::describe(parsed.error))));
            return;
        }
        session.send(parsed.message);
    } else {
        print(palette.red("unknown command: /" + command));
    }
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("miracle-cli"));
    QCoreApplication::setApplicationVersion(QString::fromUtf8(miracle::kVersionFull.data()));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Headless IRC client — the F1 protocol core with no interface."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("host"), QStringLiteral("Server to connect to."));

    const QCommandLineOption portOption({"p", "port"}, QStringLiteral("Port (default 6697)."),
                                        QStringLiteral("port"), QStringLiteral("6697"));
    const QCommandLineOption nickOption({"n", "nick"}, QStringLiteral("Nickname."),
                                        QStringLiteral("nick"), QStringLiteral("miracle"));
    const QCommandLineOption channelOption({"c", "channel"},
                                           QStringLiteral("Channel to join on connect."),
                                           QStringLiteral("channel"));
    const QCommandLineOption plainOption(QStringLiteral("plain"),
                                         QStringLiteral("Disable TLS."));
    const QCommandLineOption rawOption(QStringLiteral("raw"),
                                       QStringLiteral("Show the raw protocol in both directions."));
    const QCommandLineOption insecureOption(
        QStringLiteral("insecure"), QStringLiteral("Accept invalid TLS certificates."));

    parser.addOption(portOption);
    parser.addOption(nickOption);
    parser.addOption(channelOption);
    parser.addOption(plainOption);
    parser.addOption(rawOption);
    parser.addOption(insecureOption);
    parser.process(app);

    const QStringList positional = parser.positionalArguments();
    if (positional.isEmpty()) {
        std::cerr << "no server given — try: miracle-cli irc.libera.chat -c '#test'\n";
        return 2;
    }

    const QString host = positional.first();
    const auto port = static_cast<std::uint16_t>(parser.value(portOption).toUShort());
    const bool useTls = !parser.isSet(plainOption);
    const bool showRaw = parser.isSet(rawOption);
    const Palette palette(::isatty(fileno(stdout)) != 0);

    miracle::SessionConfig config;
    config.nick = parser.value(nickOption).toStdString();
    config.user = config.nick;
    config.realName = "MiracleIRC";
    config.alternativeNicks = {config.nick + "_", config.nick + "__"};

    miracle::EventBus bus;
    miracle::Session session(bus, config);
    miracle::net::Connection connection(bus, session);
    connection.setAllowInvalidCertificates(parser.isSet(insecureOption));

    std::string target = parser.value(channelOption).toStdString();

    bus.observe([&](const miracle::Event& event) { render(event, palette, showRaw); });

    // Join once registration completes, not before — the server rejects a
    // JOIN sent during registration.
    bus.observe([&](const miracle::Event& event) {
        if (std::holds_alternative<miracle::ev::Registered>(event) && !target.empty()) {
            session.join(target);
        }
    });

    QObject::connect(&connection, &miracle::net::Connection::diagnostic,
                     [&palette](const QString& text) {
                         print(palette.red(text.toStdString()));
                     });

    // stdin through the event loop, so typing never blocks the socket.
    QSocketNotifier stdinNotifier(fileno(stdin), QSocketNotifier::Read);
    QObject::connect(&stdinNotifier, &QSocketNotifier::activated, [&]() {
        std::string line;
        if (!std::getline(std::cin, line)) {
            QCoreApplication::quit();
            return;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        handleInput(line, session, target, palette);
    });

    connection.connectToServer(host, port, useTls);
    return QCoreApplication::exec();
}
