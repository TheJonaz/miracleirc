// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

namespace miracle::mobile {

/// What the phone's own system does for the app: notifications, staying
/// alive in the background, going to the back. Real on Android; elsewhere
/// each call does nothing, so the same QML runs on a desktop for testing.
class Platform : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool mobile READ mobile CONSTANT)

public:
    using QObject::QObject;

    [[nodiscard]] static bool mobile();

    /// Back at the top level: to the background, like any chat app, rather
    /// than quitting and dropping every connection.
    Q_INVOKABLE static void moveToBack();

    static void requestNotificationPermission();
    /// White status-bar icons, to read against the app's dark header.
    static void lightSystemBarIcons();
    static void notify(const QString& title, const QString& text);
    static void clearNotifications();

    /// Holds a foreground service, with its quiet notification showing
    /// `text`, while there is a connection worth keeping.
    static void keepAlive(bool on, const QString& text);
};

}  // namespace miracle::mobile
