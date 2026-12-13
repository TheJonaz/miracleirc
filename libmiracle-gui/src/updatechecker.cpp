// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/updatechecker.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

#include <array>

#include "miracle/version.h"

namespace miracle::gui {
namespace {

/// A version taken apart for comparison: the release numbers, whether it is a
/// pre-release (has a "-dev…" suffix), and the build date carried in that
/// suffix (0 when there is none).
struct ParsedVersion {
    std::array<int, 3> release{0, 0, 0};
    bool prerelease = false;
    qint64 date = 0;
};

ParsedVersion parseVersion(const QString& version) {
    ParsedVersion out;
    // The pre-release starts at '-' in the semantic form ("0.1.0-dev.…") or at
    // '~' in the Debian form ("0.1.0~dev…"); both must parse the same, since
    // the client knows itself by the first and reads the apt repo in the second.
    int cut = version.indexOf(QLatin1Char('-'));
    const int tilde = version.indexOf(QLatin1Char('~'));
    if (tilde >= 0 && (cut < 0 || tilde < cut)) {
        cut = tilde;
    }

    const QString core = cut < 0 ? version : version.left(cut);
    const QStringList parts = core.split(QLatin1Char('.'));
    for (int i = 0; i < 3 && i < parts.size(); ++i) {
        out.release[static_cast<std::size_t>(i)] = parts.at(i).toInt();
    }

    const QString pre = cut < 0 ? QString() : version.mid(cut + 1);
    out.prerelease = !pre.isEmpty();
    // The build date is the trailing run of digits in the pre-release.
    int i = static_cast<int>(pre.size());
    while (i > 0 && pre.at(i - 1).isDigit()) {
        --i;
    }
    if (i < pre.size()) {
        out.date = pre.mid(i).toLongLong();
    }
    return out;
}

/// Finds the `miracleirc` stanza in an apt `Packages` file and builds an
/// UpdateInfo from it. `packagesUrl` is where the file was fetched from, used
/// to resolve the pool-relative `Filename` into an absolute download URL.
///
/// This is the same file apt reads, so there is nothing to keep in sync: the
/// version the client compares against is exactly the one the repository
/// publishes.
UpdateInfo parsePackages(const QByteArray& body, const QString& packagesUrl) {
    // The repository root is the part of the URL before "/dists/"; `Filename`
    // in a Packages file is relative to it ("pool/main/m/…").
    QString base = packagesUrl;
    const int dists = base.indexOf(QStringLiteral("/dists/"));
    if (dists >= 0) {
        base = base.left(dists);
    }

    UpdateInfo info;
    QHash<QString, QString> fields;
    const auto commit = [&]() -> bool {
        if (fields.value(QStringLiteral("Package")) == QStringLiteral("miracleirc")) {
            info.version = fields.value(QStringLiteral("Version"));
            info.sha256 = fields.value(QStringLiteral("SHA256")).toLower();
            info.size = fields.value(QStringLiteral("Size")).toLongLong();
            const QString filename = fields.value(QStringLiteral("Filename"));
            if (!filename.isEmpty()) {
                info.url = QUrl(base + QLatin1Char('/') + filename);
            }
            return true;
        }
        fields.clear();
        return false;
    };

    const QList<QByteArray> lines = body.split('\n');
    for (const QByteArray& raw : lines) {
        const QString line = QString::fromUtf8(raw);
        if (line.trimmed().isEmpty()) {
            if (commit()) {
                return info;  // stanza found; nothing after it matters
            }
            continue;
        }
        // A leading space marks a folded continuation line, which none of the
        // fields we want use — skip those rather than mistake them for keys.
        if (line.at(0).isSpace()) {
            continue;
        }
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            fields.insert(line.left(colon).trimmed(), line.mid(colon + 1).trimmed());
        }
    }
    commit();  // a Packages file that does not end in a blank line
    return info;
}

/// Negative if a is older than b, positive if newer, zero if the same.
int compareVersions(const ParsedVersion& a, const ParsedVersion& b) {
    if (a.release != b.release) {
        return a.release < b.release ? -1 : 1;
    }
    // Same release numbers: a real release outranks a pre-release of it.
    if (a.prerelease != b.prerelease) {
        return a.prerelease ? -1 : 1;
    }
    // Both pre-releases of the same version: the build date orders them.
    if (a.date != b.date) {
        return a.date < b.date ? -1 : 1;
    }
    return 0;
}

/// Whether a URL may carry an update. The package it leads to is installed
/// as root, and the only thing vouching for it is the connection it came
/// over, so that connection has to be TLS. Plain http is allowed to this
/// machine alone, which is what a test of the update path needs.
bool isSafeUpdateUrl(const QUrl& url) {
    if (!url.isValid() || url.host().isEmpty()) {
        return false;
    }
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("https")) {
        return true;
    }
    const QString host = url.host().toLower();
    return scheme == QLatin1String("http") &&
           (host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1") ||
            host == QLatin1String("::1"));
}

}  // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent), net_(new QNetworkAccessManager(this)) {}

bool UpdateChecker::isNewer(const UpdateInfo& info) {
    // Genuinely newer, not merely different. Now that a dev build carries its
    // commit date, "newer" is a real ordering: a higher release, or the same
    // release built later. A stale or equal manifest — the case that used to
    // trip a spurious "update" because the build hash differed — compares as
    // not-newer and shows nothing.
    const ParsedVersion theirs = parseVersion(info.version);
    const ParsedVersion ours = parseVersion(
        QString::fromUtf8(kVersion.data(), static_cast<qsizetype>(kVersion.size())));
    return compareVersions(theirs, ours) > 0;
}

void UpdateChecker::check(const QUrl& manifestUrl) {
    if (inFlight_ || !manifestUrl.isValid()) {
        return;
    }
    if (!isSafeUpdateUrl(manifestUrl)) {
        emit checkFailed(tr("The update address is not https, so it is not used."));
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

    const QString source = manifestUrl.toString();
    QNetworkReply* reply = net_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, source, manifestUrl]() {
        reply->deleteLater();
        inFlight_ = false;

        if (reply->error() != QNetworkReply::NoError) {
            emit checkFailed(reply->errorString());
            return;
        }

        const UpdateInfo info = parsePackages(reply->readAll(), source);
        if (info.version.isEmpty() || !info.url.isValid()) {
            // No miracleirc stanza, or one without a version or filename — not
            // an error the user needs to see, just nothing to offer.
            emit upToDate();
            return;
        }

        // An offer is only passed on when it can be checked and comes from
        // where the index did: a download address on the same host, over a
        // connection as good as the one the index arrived on, and a SHA-256
        // to hold the package to. An index without a checksum is not an
        // update to install unverified; it is not an update.
        static const QRegularExpression sha256Shape(QStringLiteral("^[0-9a-f]{64}$"));
        if (!isSafeUpdateUrl(info.url) ||
            info.url.host().compare(manifestUrl.host(), Qt::CaseInsensitive) != 0 ||
            info.url.scheme() != manifestUrl.scheme() ||
            !sha256Shape.match(info.sha256).hasMatch()) {
            emit checkFailed(tr("The update index names a package that cannot be verified."));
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
