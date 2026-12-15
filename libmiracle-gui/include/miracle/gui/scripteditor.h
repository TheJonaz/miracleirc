// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

#include <functional>

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace miracle::gui {

/// The script editor: the scripts in the scripts folder on the left, the one
/// chosen on the right, and buttons to save it and load it into the client.
///
/// It edits files and nothing else. Loading and unloading are the window's
/// business, reached through the callbacks it is given, so the editor and
/// /load can never disagree about what is loaded.
class ScriptEditor : public QDialog {
    Q_OBJECT

public:
    struct Actions {
        std::function<bool(const QString& path)> isLoaded;
        /// Loads the file; returns what went wrong, or nothing.
        std::function<QStringList(const QString& path)> load;
        std::function<void(const QString& path)> unload;
    };

    ScriptEditor(QString folder, Actions actions, QWidget* parent = nullptr);

    /// Shows `path`, which may be new, asking first about unsaved changes.
    void openScript(const QString& path);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void refreshList();
    void newScript();
    bool save();
    void saveAndLoad();
    void unloadCurrent();
    /// True when it is fine to leave the current text: nothing unsaved, or
    /// the user said what to do with it.
    bool settleChanges();
    void showMessage(const QString& text, bool error = false);
    void updateButtons();

    QString folder_;
    Actions actions_;
    QString current_;  ///< The file shown, empty for none.
    QListWidget* list_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* loadButton_ = nullptr;
    QPushButton* unloadButton_ = nullptr;
    bool switching_ = false;
};

}  // namespace miracle::gui
