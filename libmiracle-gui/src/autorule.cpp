// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/autorule.h"

#include <QSettings>

namespace miracle::gui {

namespace {
constexpr QChar kSeparator = QChar(0x1f);
const char* kKey = "auto/rules";
}  // namespace

QString AutoRule::encoded() const {
    return QString(QLatin1Char(mode)) + kSeparator + mask + kSeparator + channel;
}

AutoRule AutoRule::decode(const QString& stored) {
    const QStringList parts = stored.split(kSeparator);
    AutoRule rule;
    if (parts.size() >= 1 && !parts.at(0).isEmpty()) {
        rule.mode = parts.at(0).at(0).toLatin1();
    }
    if (parts.size() >= 2) {
        rule.mask = parts.at(1);
    }
    if (parts.size() >= 3 && !parts.at(2).isEmpty()) {
        rule.channel = parts.at(2);
    }
    return rule;
}

QList<AutoRule> AutoRule::load() {
    QList<AutoRule> rules;
    for (const QString& stored :
         QSettings().value(QString::fromLatin1(kKey)).toStringList()) {
        const AutoRule rule = decode(stored);
        if (!rule.mask.isEmpty()) {
            rules.append(rule);
        }
    }
    return rules;
}

void AutoRule::save(const QList<AutoRule>& rules) {
    QStringList stored;
    stored.reserve(rules.size());
    for (const AutoRule& rule : rules) {
        stored.append(rule.encoded());
    }
    QSettings().setValue(QString::fromLatin1(kKey), stored);
}

}  // namespace miracle::gui
