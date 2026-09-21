// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>

#include "miracle/gui/theme.h"

class QLabel;
class QPlainTextEdit;
class QTimer;

namespace miracle::gui {

/// A notepad, kept beside the configuration as a plain text file.
///
/// Modeless, like the channel list: notes are something you keep open next to
/// a conversation, not a dialog you answer and dismiss. The text is written
/// to disk as it is typed rather than on a Save button, because a notepad
/// that can lose what you put in it is not worth the name — and the path is
/// shown and copyable, so the file can be handed to something else (an
/// editor, a script, an assistant you are pasting to) without going hunting
/// for it.
class NotesWindow : public QDialog {
    Q_OBJECT

public:
    explicit NotesWindow(QWidget* parent = nullptr);

    void setTheme(const Theme& theme);

    /// The file the notes live in. Absolute, and stable across runs.
    [[nodiscard]] static QString filePath();

protected:
    /// Not closeEvent: Escape leaves a dialog through reject(), which hides it
    /// without ever sending one, and the window would come back the wrong
    /// size. Every way out passes through here.
    void hideEvent(QHideEvent* event) override;

private:
    void load();
    void save();
    void scheduleSave();
    void copyPath();

    QPlainTextEdit* editor_ = nullptr;
    QLabel* pathLabel_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer* saveTimer_ = nullptr;
    bool dirty_ = false;
};

}  // namespace miracle::gui
