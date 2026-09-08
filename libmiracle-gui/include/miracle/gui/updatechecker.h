// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

#include <cstdint>

class QNetworkAccessManager;

namespace miracle::gui {

/// What the manifest advertises.
struct UpdateInfo {
    QString version;   ///< Semantic version, e.g. "0.1.0-dev".
    QString build;     ///< The commit it was built from, e.g. "8c997c9b".
    QUrl url;          ///< Where the .deb lives.
    QString sha256;    ///< Lower-case hex; the download is checked against it.
    qint64 size = 0;   ///< Bytes, for a progress bar that knows its end.
};

/// Polls a small JSON manifest and decides whether what it advertises is
/// newer than this build.
///
/// Quiet by design. It reports through signals and never puts a window on
/// screen: a new version is a mark in the status bar, not an interruption,
/// so the decision to show anything belongs to whoever owns the status bar,
/// not here.
class UpdateChecker : public QObject {
    Q_OBJECT

public:
    explicit UpdateChecker(QObject* parent = nullptr);

    /// Fetches `manifestUrl` and, if it parses, compares it against this
    /// build. Safe to call on a timer: a check already in flight is ignored
    /// rather than stacked.
    void check(const QUrl& manifestUrl);

    /// True when `info` names something this build should offer to install: a
    /// higher semantic version, or the same version built from a different
    /// commit than the one running. A lower version is never an update, so a
    /// rolled-back channel cannot talk a client into downgrading itself.
    [[nodiscard]] static bool isNewer(const UpdateInfo& info);

signals:
    void updateAvailable(const miracle::gui::UpdateInfo& info);
    void upToDate();
    void checkFailed(const QString& reason);

private:
    QNetworkAccessManager* net_;
    bool inFlight_ = false;
};

}  // namespace miracle::gui
