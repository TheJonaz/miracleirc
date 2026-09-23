// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/mediauploader.h"

#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QVariant>

namespace miracle::gui {

namespace {

QString endpoint() {
    return QSettings()
        .value(QStringLiteral("media/url"), QStringLiteral("https://media.thern.io/upload"))
        .toString()
        .trimmed();
}

QString token() {
    return QSettings().value(QStringLiteral("media/token")).toString().trimmed();
}

QString fieldName() {
    const QString name =
        QSettings().value(QStringLiteral("media/field"), QStringLiteral("file")).toString();
    return name.isEmpty() ? QStringLiteral("file") : name;
}

/// The link out of the host's answer. The documented shape is {"url": "..."},
/// and an error is {"error": "..."}; anything else that is a bare URL is
/// taken as one, so a host that answers in plain text still works.
QString linkFrom(const QByteArray& body, QString* error) {
    const QJsonDocument json = QJsonDocument::fromJson(body);
    if (json.isObject()) {
        const QJsonObject object = json.object();
        const QString reported = object.value(QStringLiteral("error")).toString();
        if (!reported.isEmpty()) {
            *error = reported;
            return {};
        }
        const QString url = object.value(QStringLiteral("url")).toString();
        if (!url.isEmpty()) {
            return url;
        }
    }
    const QString text = QString::fromUtf8(body).trimmed();
    if (text.startsWith(QLatin1String("http://")) || text.startsWith(QLatin1String("https://"))) {
        return text.section(QLatin1Char('\n'), 0, 0).trimmed();
    }
    return {};
}

}  // namespace

MediaUploader::MediaUploader(QObject* parent)
    : QObject(parent), network_(new QNetworkAccessManager(this)) {}

bool MediaUploader::upload(const QByteArray& bytes, const QString& filename,
                           const QString& contentType, QString* problem) {
    const auto refuse = [problem](const QString& why) {
        if (problem != nullptr) {
            *problem = why;
        }
        return false;
    };

    if (reply_ != nullptr) {
        return refuse(tr("An upload is already running."));
    }
    if (bytes.isEmpty()) {
        return refuse(tr("There is nothing to upload."));
    }
    if (bytes.size() > kMaxBytes) {
        return refuse(tr("%1 is %2 MB; the host takes %3 MB at most.")
                          .arg(filename)
                          .arg(bytes.size() / (1024.0 * 1024.0), 0, 'f', 1)
                          .arg(kMaxBytes / (1024 * 1024)));
    }
    const QUrl url(endpoint());
    if (!url.isValid() || url.host().isEmpty()) {
        return refuse(tr("No media host is set (Settings → Media)."));
    }

    auto* multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentTypeHeader, contentType);
    part.setHeader(QNetworkRequest::ContentDispositionHeader,
                   QStringLiteral("form-data; name=\"%1\"; filename=\"%2\"")
                       .arg(fieldName(), QString(filename).remove(QLatin1Char('"'))));
    part.setBody(bytes);
    multiPart->append(part);

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    const QString secret = token();
    if (!secret.isEmpty()) {
        // "Bearer <token>" unless the token already spells out its own scheme,
        // so a host wanting a bare token in the header can have one.
        const bool hasScheme = secret.contains(QLatin1Char(' '));
        request.setRawHeader("Authorization",
                             (hasScheme ? secret : QStringLiteral("Bearer ") + secret).toUtf8());
    }

    reply_ = network_->post(request, multiPart);
    multiPart->setParent(reply_);  // freed with the reply, whichever way it ends

    connect(reply_, &QNetworkReply::uploadProgress, this, &MediaUploader::progress);
    connect(reply_, &QNetworkReply::finished, this, [this]() { finish(reply_); });
    return true;
}

void MediaUploader::cancel() {
    if (reply_ != nullptr) {
        QNetworkReply* reply = reply_;
        reply_ = nullptr;  // cleared first: abort() fires finished()
        reply->abort();
        reply->deleteLater();
    }
}

void MediaUploader::finish(QNetworkReply* reply) {
    if (reply == nullptr) {
        return;
    }
    reply_ = nullptr;
    reply->deleteLater();

    const QByteArray body = reply->readAll();
    QString reported;
    const QString link = linkFrom(body, &reported);
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (!reported.isEmpty()) {
        emit failed(reported);  // the host's own words are better than ours
        return;
    }
    if (reply->error() != QNetworkReply::NoError && link.isEmpty()) {
        // Qt's own wording for a connection that died mid-upload is "Unknown
        // error", which tells nobody anything. Say what is actually known:
        // the status when there was one, and where it was going when there
        // was not.
        if (status > 0) {
            emit failed(tr("The media host answered %1.").arg(status));
        } else {
            const QString detail = reply->errorString();
            emit failed(detail.isEmpty() || detail == QLatin1String("Unknown error")
                            ? tr("Could not reach %1.").arg(endpoint())
                            : detail);
        }
        return;
    }
    if (link.isEmpty()) {
        emit failed(tr("The media host gave no link back."));
        return;
    }
    emit uploaded(QUrl(link));
}

}  // namespace miracle::gui
