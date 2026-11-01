// SPDX-License-Identifier: GPL-3.0-or-later

// MiracleIRC for phones: the same protocol core as the desktop client, with a
// touch interface in Qt Quick on top.

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QtQml>

#include "ircclient.h"
#include "platform.h"

using miracle::mobile::IrcClient;
using miracle::mobile::MessageModel;
using miracle::mobile::Platform;

int main(int argc, char* argv[]) {
    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("MiracleIRC"));
    QGuiApplication::setApplicationName(QStringLiteral("MiracleIRC Mobile"));
    QQuickStyle::setStyle(QStringLiteral("Material"));

    IrcClient client;
    Platform platform;

    // A system notification only when the app is out of sight; in front, the
    // window list's badges already say where something happened.
    QObject::connect(&client, &IrcClient::notify, &app,
                     [&app](const QString& title, const QString& text) {
                         if (app.applicationState() != Qt::ApplicationActive) {
                             Platform::notify(title, text);
                         }
                     });

    // The quiet "connected" notification, kept while anything is connected
    // or trying to be; its text updated only when it would read differently.
    auto keepAlive = [&client]() {
        static QString shown;
        int connected = 0;
        int trying = 0;
        for (const QVariant& network : client.networks()) {
            const QVariantMap map = network.toMap();
            connected += map.value(QStringLiteral("connected")).toBool() ? 1 : 0;
            trying += map.value(QStringLiteral("connecting")).toBool() ? 1 : 0;
        }
        const QString text =
            connected + trying == 0 ? QString()
            : connected == 0        ? QObject::tr("Connecting…")
                                    : QObject::tr("Connected to %n network(s)", nullptr, connected);
        if (text != shown) {
            shown = text;
            Platform::keepAlive(!text.isEmpty(), text);
        }
    };
    QObject::connect(&client, &IrcClient::networksChanged, &app, keepAlive);
    keepAlive();

    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &client,
                     [&client](Qt::ApplicationState state) {
                         if (state == Qt::ApplicationActive) {
                             Platform::clearNotifications();
                             client.resume();
                         }
                     });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &client, [&client]() {
        client.shutdown();
        Platform::keepAlive(false, QString());
    });

    Platform::requestNotificationPermission();

    qmlRegisterSingletonInstance("MiracleIRC.Backend", 1, 0, "Client", &client);
    qmlRegisterSingletonInstance("MiracleIRC.Backend", 1, 0, "Platform", &platform);
    qmlRegisterUncreatableType<MessageModel>("MiracleIRC.Backend", 1, 0, "MessageModel",
                                             QStringLiteral("Owned by the client"));

    QQmlApplicationEngine engine;
    // After the window exists, or there are no bars to restyle yet.
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                     []() { Platform::lightSystemBarIcons(); });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     []() { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("MiracleIRC", "Main");
    return QGuiApplication::exec();
}
