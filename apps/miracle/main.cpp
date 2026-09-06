// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QCommandLineParser>

#include "miracle/eventbus.h"
#include "miracle/gui/mainwindow.h"
#include "miracle/net/connection.h"
#include "miracle/session.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MiracleIRC"));
    QApplication::setApplicationVersion(QStringLiteral("0.0.1"));
    QApplication::setOrganizationName(QStringLiteral("MiracleIRC"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("An mIRC-shaped IRC client for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("host"),
                                 QStringLiteral("Server to connect to on startup."));

    const QCommandLineOption portOption({"p", "port"}, QStringLiteral("Port (default 6697)."),
                                        QStringLiteral("port"), QStringLiteral("6697"));
    const QCommandLineOption nickOption({"n", "nick"}, QStringLiteral("Nickname."),
                                        QStringLiteral("nick"), QStringLiteral("miracle"));
    const QCommandLineOption channelOption({"c", "channel"},
                                           QStringLiteral("Channel to join on connect."),
                                           QStringLiteral("channel"));
    const QCommandLineOption plainOption(QStringLiteral("plain"), QStringLiteral("Disable TLS."));
    const QCommandLineOption lightOption(QStringLiteral("light"),
                                         QStringLiteral("Start with the light theme."));

    parser.addOption(portOption);
    parser.addOption(nickOption);
    parser.addOption(channelOption);
    parser.addOption(plainOption);
    parser.addOption(lightOption);
    parser.process(app);

    miracle::SessionConfig config;
    config.nick = parser.value(nickOption).toStdString();
    config.user = config.nick;
    config.realName = "MiracleIRC";
    config.alternativeNicks = {config.nick + "_", config.nick + "__"};

    // The order here is the architecture: one bus, a session that knows the
    // protocol and nothing else, a connection that owns the socket, and a
    // window that is an ordinary subscriber like any other.
    miracle::EventBus bus;
    miracle::Session session(bus, config);
    miracle::net::Connection connection(bus, session);
    miracle::gui::MainWindow window(bus, session, connection);

    if (parser.isSet(lightOption)) {
        window.setTheme(miracle::gui::Theme::light());
    }
    if (!parser.value(channelOption).isEmpty()) {
        window.autoJoin(parser.value(channelOption));
    }

    window.show();

    const QStringList positional = parser.positionalArguments();
    if (!positional.isEmpty()) {
        window.connectToServer(positional.first(),
                               static_cast<std::uint16_t>(parser.value(portOption).toUShort()),
                               !parser.isSet(plainOption));
    }

    return QApplication::exec();
}
