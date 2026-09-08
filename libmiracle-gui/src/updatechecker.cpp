// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/updatechecker.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <array>

#include "miracle/version.h"

namespace miracle::gui {
namespace {

/// The three numbers of a semantic version, with any pre-release suffix
/// dropped. "0.1.0-dev" and "0.1.0" compare equal here, which is what we
/// want: the suffix says "not yet released", not "older than".
std::array<int, 3> versionTriple(const QString& version) {
    std::array<int, 3> out{0, 0, 0};
    const QString core = version.section(QLatin1Char('-'), 0, 0);
    const QStringList parts = core.split(QLatin1Char('.'));
    for (int i = 0; i < 3 && i < parts.size(); ++i) {
        out[static_cast<std::size_t>(i)] = parts.at(i).toInt();
    }
    return out;
}

}  // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent), net_(new QNetworkAccessManager(this)) {}

bool UpdateChecker::isNewer(const UpdateInfo& info) {
    const std::array<int, 3> theirs = versionTriple(info.version);
    const std::array<int, 3> ours{kVersionMajor, kVersionMinor, kVersionPatch};

    if (theirs > ours) {
        return true;   // a real release ahead of us
    }
    if (theirs < ours) {
        return false;  // never offer a downgrade, even from the CDN
    }
    // Same version: the build id is the tie-breaker. On a channel that only
    // ever moves forward, a build that differs from ours is a build that came
    // after ours — the exact case the -dev line lives in, where the number
    // stays put and the commit is what changes.
    return !info.build.isEmpty() &&
           info.build != QString::fromUtf8(kBuildId.data(),
                                           static_cast<qsizetype>(kBuildId.size()));
}

void UpdateChecker::check(const QUrl& manifestUrl) {
    if (inFlight_ || !manifestUrl.isValid()) {
        return;
    }
    inFlight_ = true;

    QNetworkRequest request(manifestUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("MiracleIRC/%1")
                          .arg(QString::fromUtf8(kVersion.data(),
                                                 static_cast<qsizetype>(kVersion.size()))));

    QNetworkReply* reply = net_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        inFlight_ = false;

        if (reply->error() != QNetworkReply::NoError) {
            emit checkFailed(reply->errorString());
            return;
        }

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            emit checkFailed(tr("The update manifest was not valid JSON."));
            return;
        }

        const QJsonObject object = doc.object();
        UpdateInfo info;
        info.version = object.value(QStringLiteral("version")).toString();
        info.build = object.value(QStringLiteral("build")).toString();
        info.url = QUrl(object.value(QStringLiteral("url")).toString());
        info.sha256 = object.value(QStringLiteral("sha256")).toString().toLower();
        info.size = static_cast<qint64>(object.value(QStringLiteral("size")).toDouble());

        if (info.version.isEmpty() || !info.url.isValid()) {
            emit checkFailed(tr("The update manifest was missing a version or URL."));
            return;
        }

        if (isNewer(info)) {
            emit updateAvailable(info);
        } else {
            emit upToDate();
        }
    });
}

}  // namespace miracle::gui
