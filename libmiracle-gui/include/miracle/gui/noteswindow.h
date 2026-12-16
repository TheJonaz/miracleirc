// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

#include "miracle/gui/theme.h"

class QLabel;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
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

    /// Where checked notes are sent as ideas: a new issue on the project's
    /// tracker, filled in and left for the user to submit. When the list is
    /// too long for a link, the body asks for a paste and *tooLong is set.
    [[nodiscard]] static QString ideaUrl(const QStringList& ideas, bool* tooLong = nullptr);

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

    // The checklist: every non-empty line of the notes, with a box beside it.
    // The text stays the one source; which lines are ticked is kept apart, by
    // their text, so the file is still plain notes any editor can open.
    void rebuildChecklist();
    void checklistItemChanged(QListWidgetItem* item);
    void jumpToLine(QListWidgetItem* item);
    void updateChecklistButtons();
    [[nodiscard]] QStringList checkedIdeas() const;
    void sendChecked();
    void copyChecked();
    void uncheckAll();

    QTabWidget* tabs_ = nullptr;
    QPlainTextEdit* editor_ = nullptr;
    QListWidget* checklist_ = nullptr;
    QPushButton* sendButton_ = nullptr;
    QPushButton* copyCheckedButton_ = nullptr;
    QPushButton* uncheckButton_ = nullptr;
    QLabel* checkedCount_ = nullptr;
    QStringList checked_;
    QLabel* pathLabel_ = nullptr;
    QLabel* status_ = nullptr;
    QTimer* saveTimer_ = nullptr;
    bool dirty_ = false;
};

}  // namespace miracle::gui
