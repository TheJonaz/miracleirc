// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>

#include "miracle/gui/identd.h"

class QLabel;
class QProcess;
class QPushButton;
class QStackedWidget;

namespace miracle::gui {

/// View → Settings, laid out like mIRC's Options: a category tree on the
/// left, the selected page on the right, and OK / Cancel / Help along the
/// bottom.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    /// `currentTheme` ("dark", "light" or "mirc") preselects the Themes page.
    explicit SettingsDialog(QWidget* parent = nullptr,
                            const QString& currentTheme = QStringLiteral("dark"));

signals:
    /// Emitted live when a theme is picked, so the window can apply it behind
    /// the still-open dialog.
    void themeChosen(const QString& name);

private:
    [[nodiscard]] QWidget* buildIdentPage();
    [[nodiscard]] QWidget* buildThemesPage(const QString& currentTheme);

    /// Cancel undoes a live theme change; OK keeps it.
    void cancel();

    void refresh();
    /// Runs a privileged command through pkexec and refreshes when it ends.
    /// The dialog stays usable while it runs: apt can take a minute, and a
    /// frozen window is indistinguishable from a crashed one.
    void runPrivileged(const QStringList& command, const QString& runningText);

    IdentdStatus status_;
    QStackedWidget* stack_ = nullptr;
    QString initialTheme_;  ///< The theme when the dialog opened, for Cancel.

    QLabel* summary_ = nullptr;
    QLabel* detail_ = nullptr;
    QLabel* progress_ = nullptr;
    QPushButton* enable_ = nullptr;
    QPushButton* install_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QProcess* running_ = nullptr;
};

}  // namespace miracle::gui
