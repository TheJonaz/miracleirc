// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QChar>
#include <QList>
#include <QString>
#include <QStringList>

namespace miracle::gui {

/// One standing instruction: give whoever matches `mask` this mode when they
/// join a channel matching `channel`.
///
/// The mask is the usual `nick!user@host` with `*` and `?`, matched without
/// regard to case — a host is the point of it, since a nick can be changed by
/// anyone and a host usually cannot. `channel` is a pattern too, so `#dev*`
/// or a bare `*` for everywhere.
struct AutoRule {
    QString mask;
    QString channel = QStringLiteral("*");
    char mode = 'v';  ///< 'o' for op, 'v' for voice.

    [[nodiscard]] bool operator==(const AutoRule& other) const noexcept {
        return mode == other.mode && mask == other.mask && channel == other.channel;
    }

    /// What the settings file holds, one string per rule. Unit separators
    /// because a mask may hold almost anything else, and the on-TEXT scripts
    /// next door already store themselves the same way.
    [[nodiscard]] QString encoded() const;
    [[nodiscard]] static AutoRule decode(const QString& stored);

    [[nodiscard]] static QList<AutoRule> load();
    static void save(const QList<AutoRule>& rules);
};

}  // namespace miracle::gui
