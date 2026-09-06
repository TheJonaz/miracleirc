// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>

#include "miracle/gui/identd.h"

class QLabel;
class QProcess;
class QPushButton;

namespace miracle::gui {

/// View → Settings.
///
/// One page so far, because there is one thing here worth a setting that the
/// command line cannot already say. It is laid out as a page in a list so
/// that the second one does not require rearranging the first.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget* parent = nullptr);

private:
    void refresh();
    /// Runs a privileged command through pkexec and refreshes when it ends.
    /// The dialog stays usable while it runs: apt can take a minute, and a
    /// frozen window is indistinguishable from a crashed one.
    void runPrivileged(const QStringList& command, const QString& runningText);

    IdentdStatus status_;

    QLabel* summary_ = nullptr;
    QLabel* detail_ = nullptr;
    QLabel* progress_ = nullptr;
    QPushButton* enable_ = nullptr;
    QPushButton* install_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QProcess* running_ = nullptr;
};

}  // namespace miracle::gui
