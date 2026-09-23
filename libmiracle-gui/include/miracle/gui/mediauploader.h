// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace miracle::gui {

/// Puts a file on a media host and hands back the link to paste.
///
/// Built for media.thern.io — `POST /upload` with a bearer token, multipart
/// body, a JSON reply carrying `url` — but nothing here is specific to it:
/// the endpoint, the token and the field name are settings, so any host that
/// takes a multipart POST and answers with a URL will do.
///
/// One upload at a time. A second call while one is in flight is refused
/// rather than queued: the button that starts it is disabled for the
/// duration, and a queue would only hide a stuck request.
class MediaUploader : public QObject {
    Q_OBJECT

public:
    explicit MediaUploader(QObject* parent = nullptr);

    /// What the host will not take, so a 25 MB limit is a message rather
    /// than a round trip that ends in 413.
    static constexpr qint64 kMaxBytes = 25LL * 1024 * 1024;

    /// Sends `bytes` as `filename`. `contentType` is a hint for the host;
    /// media.thern.io sniffs the content and picks the extension itself, so
    /// a wrong guess costs nothing. Returns false when one is already in
    /// flight, the endpoint is not configured, or the file is too big — with
    /// `problem` set to what to tell the user.
    bool upload(const QByteArray& bytes, const QString& filename,
                const QString& contentType, QString* problem);

    [[nodiscard]] bool busy() const noexcept { return reply_ != nullptr; }

    /// Gives up on the upload in flight, if any.
    void cancel();

signals:
    /// The host took it. `url` is what to put in the message.
    void uploaded(const QUrl& url);
    void failed(const QString& reason);
    /// Bytes sent and total, for a status line that knows its end.
    void progress(qint64 sent, qint64 total);

private:
    void finish(QNetworkReply* reply);

    QNetworkAccessManager* network_ = nullptr;
    QNetworkReply* reply_ = nullptr;
};

}  // namespace miracle::gui
