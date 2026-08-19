// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QCommandLineParser>

#include "mircale/eventbus.h"
#include "mircale/gui/mainwindow.h"
#include "mircale/net/connection.h"
#include "mircale/session.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("MircaleIRC"));
    QApplication::setApplicationVersion(QStringLiteral("0.0.1"));
    QApplication::setOrganizationName(QStringLiteral("MircaleIRC"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("An mIRC-shaped IRC client for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("host"),
                                 QStringLiteral("Server to connect to on startup."));

    const QCommandLineOption portOption({"p", "port"}, QStringLiteral("Port (default 6697)."),
                                        QStringLiteral("port"), QStringLiteral("6697"));
    const QCommandLineOption nickOption({"n", "nick"}, QStringLiteral("Nickname."),
                                        QStringLiteral("nick"), QStringLiteral("mircale"));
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

    mircale::SessionConfig config;
    config.nick = parser.value(nickOption).toStdString();
    config.user = config.nick;
    config.realName = "MircaleIRC";
    config.alternativeNicks = {config.nick + "_", config.nick + "__"};

    // The order here is the architecture: one bus, a session that knows the
    // protocol and nothing else, a connection that owns the socket, and a
    // window that is an ordinary subscriber like any other.
    mircale::EventBus bus;
    mircale::Session session(bus, config);
    mircale::net::Connection connection(bus, session);
    mircale::gui::MainWindow window(bus, session, connection);

    if (parser.isSet(lightOption)) {
        window.setTheme(mircale::gui::Theme::light());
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
