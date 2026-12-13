// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QSettings>
#include <QStyleFactory>

#include <utility>

#include "miracle/eventbus.h"
#include "miracle/gui/mainwindow.h"
#include "miracle/net/connection.h"
#include "miracle/session.h"
#include "miracle/version.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    // Fusion honours an application palette on every platform, which is what
    // lets a theme colour the whole window — menus, toolbar, dialogs and all —
    // rather than only the widgets that paint themselves.
    if (QStyle* fusion = QStyleFactory::create(QStringLiteral("Fusion"))) {
        QApplication::setStyle(fusion);
    }
    QApplication::setApplicationName(QStringLiteral("MiracleIRC"));
    QApplication::setApplicationVersion(QString::fromUtf8(miracle::kVersionFull.data()));
    QApplication::setOrganizationName(QStringLiteral("MiracleIRC"));
    // Names the .desktop file so the shell can match the window to the
    // installed icon instead of falling back to a generic one.
    QGuiApplication::setDesktopFileName(QStringLiteral("miracleirc"));

    // The settings file holds server, SASL and oper passwords in plain text,
    // and Qt creates it with whatever the umask allows — readable by everyone
    // on the machine, usually. It is closed to all but its owner before
    // anything is written to it, and again on every start, so a file made by
    // an older build is put right too. Later writes keep the permissions.
    {
        QSettings settings;
        if (!QFileInfo::exists(settings.fileName())) {
            settings.setValue(QStringLiteral("security/created"), true);
            settings.sync();
        }
        QFile::setPermissions(settings.fileName(),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }

    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/hicolor/%1x%1/apps/miracleirc.png").arg(size));
    }
    QApplication::setWindowIcon(icon);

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
    const QCommandLineOption insecureOption(
        QStringLiteral("insecure"), QStringLiteral("Accept invalid TLS certificates."));
    const QCommandLineOption lightOption(QStringLiteral("light"),
                                         QStringLiteral("Start with the light theme."));
    const QCommandLineOption mircOption(QStringLiteral("mirc"),
                                        QStringLiteral("Start with the mIRC theme."));
    const QCommandLineOption northernOption(QStringLiteral("northern"),
                                            QStringLiteral("Start with the NorthernIRC theme."));
    const QCommandLineOption transparentOption(QStringLiteral("transparent"),
                                               QStringLiteral("Start with the Transparent theme."));

    parser.addOption(portOption);
    parser.addOption(nickOption);
    parser.addOption(channelOption);
    parser.addOption(plainOption);
    parser.addOption(insecureOption);
    parser.addOption(lightOption);
    parser.addOption(mircOption);
    parser.addOption(northernOption);
    parser.addOption(transparentOption);
    parser.process(app);

    miracle::SessionConfig config;
    config.nick = parser.value(nickOption).toStdString();
    config.user = config.nick;
    config.realName = "MiracleIRC";
    // What a CTCP VERSION reply announces — the real version and the home page.
    config.version = QStringLiteral("Miracle IRC %1 - https://miracle.thern.io")
                         .arg(QString::fromUtf8(miracle::kVersionShort.data(),
                                                static_cast<qsizetype>(miracle::kVersionShort.size())))
                         .toStdString();
    config.alternativeNicks = {config.nick + "_", config.nick + "__"};

    // The window owns its networks — each a bus, a session that knows the
    // protocol and nothing else, and a connection that owns the socket — so it
    // can hold more than one. It opens with this identity on the first.
    miracle::gui::MainWindow window(std::move(config));

    // applyThemeNamed, not setTheme, so the flag also updates the remembered
    // choice — the Settings dialog then shows the theme that is actually on
    // screen, and it carries to the next launch.
    if (parser.isSet(lightOption)) {
        window.applyThemeNamed(QStringLiteral("light"));
    }
    if (parser.isSet(mircOption)) {
        window.applyThemeNamed(QStringLiteral("mirc"));
    }
    if (parser.isSet(northernOption)) {
        window.applyThemeNamed(QStringLiteral("northern"));
    }
    if (parser.isSet(transparentOption)) {
        window.applyThemeNamed(QStringLiteral("transparent"));
    }
    if (!parser.value(channelOption).isEmpty()) {
        window.autoJoin(parser.value(channelOption));
    }

    window.show();

    const QStringList positional = parser.positionalArguments();
    if (!positional.isEmpty()) {
        const bool useTls = !parser.isSet(plainOption);
        // --plain without --port means the plaintext default, not the TLS one.
        const auto port = static_cast<std::uint16_t>(
            parser.isSet(portOption) ? parser.value(portOption).toUShort()
                                     : (useTls ? 6697 : 6667));
        window.connectToServer(positional.first(), port, useTls, parser.isSet(insecureOption));
    } else {
        // No server named on the command line: dial whatever was open last
        // time. An explicit host on the command line takes precedence and
        // suppresses this, so `miracle irc.example.net` does just that.
        window.restoreOpenNetworks();
    }

    return QApplication::exec();
}
