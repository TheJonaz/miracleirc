// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QDialog>
#include <QHash>

#include "miracle/gui/panelopacity.h"
#include "miracle/gui/identd.h"
#include "miracle/gui/theme.h"

class QLabel;
class QProcess;
class QPushButton;
class QStackedWidget;
class QTreeWidget;

namespace miracle::gui {

/// View → Settings, laid out like mIRC's Options: a category tree on the
/// left, the selected page on the right, and OK / Cancel / Help along the
/// bottom.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    /// `currentTheme` names the theme ("dark", "light", "mirc", "neon") and
    /// preselects the Themes page; `themeColors` are its colours as they are
    /// on screen right now, so the Colors page can show each swatch.
    explicit SettingsDialog(QWidget* parent, const QString& currentTheme,
                            const Theme& themeColors);

    /// Repaints the Colors page swatches from `theme`. The window calls this
    /// after it applies a theme pick, a colour tweak or a reset, so the
    /// swatches always match what is on screen.
    void showThemeColors(const Theme& theme);

signals:
    /// Emitted live when a theme is picked, so the window can apply it behind
    /// the still-open dialog.
    void themeChosen(const QString& name);

    /// Emitted when a single colour is chosen on the Colors page: the role's
    /// id (as in Theme::colorRoles) and the new colour.
    void colorChosen(const QString& roleId, const QColor& color);

    /// Emitted when "Reset to theme defaults" is pressed on the Colors page.
    void colorsReset();

    /// Emitted live as any of the panel-opacity sliders moves, carrying all
    /// three (100 = solid), so the window can apply them behind the dialog.
    void opacityChanged(PanelOpacity opacity);

    /// Emitted when the font family or size is chosen, or reset to the
    /// theme's own. The new values are in the settings; the window re-applies
    /// its theme to pick them up.
    void fontChanged();

    /// The auto op/voice list was edited here; the window re-reads it.
    void autoRulesChanged();

    /// The ignore list was edited here; the window re-reads it.
    void ignoreListChanged();

    /// Whether your own nick highlights, or the list of other words that do,
    /// was changed here; the window re-reads both.
    void highlightsChanged();

    /// A module was switched on or off here; the window loads or unloads it.
    void modulesChanged();

private:
    /// The three panel opacities as the sliders have them; each slider writes
    /// its own field and the whole set goes out with every change.
    PanelOpacity opacity_;
    QTreeWidget* autoTree_ = nullptr;
    QTreeWidget* ignoreTree_ = nullptr;
    QTreeWidget* wordsTree_ = nullptr;

    [[nodiscard]] QWidget* buildIdentPage();
    [[nodiscard]] QWidget* buildMediaPage();
    [[nodiscard]] QWidget* buildAutoPage();
    void showAutoRules();
    [[nodiscard]] QWidget* buildIgnorePage();
    void showIgnoreMasks();
    [[nodiscard]] QWidget* buildHighlightPage();
    /// Where CTCP, notices and new queries land, and the binary translator.
    [[nodiscard]] QWidget* buildMessagesPage();
    void showHighlightWords();
    [[nodiscard]] QWidget* buildThemesPage(const QString& currentTheme,
                                           const Theme& themeColors);
    [[nodiscard]] QWidget* buildColorsPage(const Theme& theme);
    [[nodiscard]] QWidget* buildGeneralPage();
    /// The optional parts of the client, each off until switched on.
    [[nodiscard]] QWidget* buildModulesPage();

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

    /// The Colors page's swatch buttons, keyed by role id, so showThemeColors
    /// can repaint each without rebuilding the page.
    QHash<QString, QPushButton*> swatches_;

    QLabel* summary_ = nullptr;
    QLabel* detail_ = nullptr;
    QLabel* progress_ = nullptr;
    QPushButton* enable_ = nullptr;
    QPushButton* install_ = nullptr;
    QPushButton* refresh_ = nullptr;
    QProcess* running_ = nullptr;
};

}  // namespace miracle::gui
