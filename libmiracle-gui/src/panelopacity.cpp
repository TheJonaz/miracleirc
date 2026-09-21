// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/panelopacity.h"

#include <QSettings>
#include <QString>

namespace miracle::gui {

namespace {

/// The single slider these three replaced. Reading it as each one's default
/// means a client that was set to 46% comes back at 46% across the board
/// rather than solid.
constexpr auto kLegacyKey = "panels/opacity";
constexpr auto kServerListKey = "panels/opacity-serverlist";
constexpr auto kChatKey = "panels/opacity-chat";
constexpr auto kNickListKey = "panels/opacity-nicklist";

}  // namespace

PanelOpacity PanelOpacity::load(QSettings& settings) {
    const int legacy = settings.value(QString::fromLatin1(kLegacyKey), 100).toInt();
    PanelOpacity opacity;
    opacity.serverList = settings.value(QString::fromLatin1(kServerListKey), legacy).toInt();
    opacity.chat = settings.value(QString::fromLatin1(kChatKey), legacy).toInt();
    opacity.nickList = settings.value(QString::fromLatin1(kNickListKey), legacy).toInt();
    return opacity;
}

void PanelOpacity::save(QSettings& settings) const {
    settings.setValue(QString::fromLatin1(kServerListKey), serverList);
    settings.setValue(QString::fromLatin1(kChatKey), chat);
    settings.setValue(QString::fromLatin1(kNickListKey), nickList);
    // The old key is kept in step so a downgrade to a build that only knows
    // the one slider still lands somewhere sensible.
    settings.setValue(QString::fromLatin1(kLegacyKey), qMin(qMin(serverList, chat), nickList));
}

}  // namespace miracle::gui
