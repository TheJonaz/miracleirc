// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform.h"

#include <QHash>

#if defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace miracle::mobile {

#if defined(Q_OS_ANDROID)

namespace {

constexpr const char* kNotifier = "io/github/jonaz/miracleirc/Notifier";

QJniObject context() {
    return QNativeInterface::QAndroidApplication::context();
}

QJniObject javaString(const QString& text) {
    return QJniObject::fromString(text);
}

}  // namespace

bool Platform::mobile() {
    return true;
}

void Platform::moveToBack() {
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        context().callMethod<jboolean>("moveTaskToBack", "(Z)Z", jboolean(true));
    });
}

void Platform::requestNotificationPermission() {
    QJniObject::callStaticMethod<void>(kNotifier, "requestPermission",
                                       "(Landroid/app/Activity;)V", context().object());
}

void Platform::lightSystemBarIcons() {
    QJniObject::callStaticMethod<void>(kNotifier, "lightSystemBarIcons",
                                       "(Landroid/app/Activity;)V", context().object());
}

void Platform::notify(const QString& title, const QString& text) {
    // One notification per title — per sender or channel — so a busy
    // conversation updates its own rather than stacking up dozens.
    static QHash<QString, int> ids;
    const int id = ids.contains(title) ? ids.value(title) : ids.insert(title, 100 + ids.size()).value();
    QJniObject::callStaticMethod<void>(
        kNotifier, "notify", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;I)V",
        context().object(), javaString(title).object<jstring>(), javaString(text).object<jstring>(),
        jint(id));
}

void Platform::clearNotifications() {
    QJniObject::callStaticMethod<void>(kNotifier, "clearAll", "(Landroid/content/Context;)V",
                                       context().object());
}

void Platform::keepAlive(bool on, const QString& text) {
    if (on) {
        QJniObject::callStaticMethod<void>(kNotifier, "startService",
                                           "(Landroid/content/Context;Ljava/lang/String;)V",
                                           context().object(), javaString(text).object<jstring>());
    } else {
        QJniObject::callStaticMethod<void>(kNotifier, "stopService",
                                           "(Landroid/content/Context;)V", context().object());
    }
}

#else

// iOS and the desktop. iOS suspends a backgrounded app's sockets whatever it
// does, so there is no keep-alive to hold; notifications there want
// UNUserNotificationCenter, which is still to be written.

bool Platform::mobile() {
#if defined(Q_OS_IOS)
    return true;
#else
    return false;
#endif
}

void Platform::moveToBack() {}
void Platform::requestNotificationPermission() {}
void Platform::lightSystemBarIcons() {}
void Platform::notify(const QString& /*title*/, const QString& /*text*/) {}
void Platform::clearNotifications() {}
void Platform::keepAlive(bool /*on*/, const QString& /*text*/) {}

#endif

}  // namespace miracle::mobile
