// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QImage>
#include <QLineEdit>
#include <QStringList>

#include <functional>

namespace miracle::gui {

/// The edit box.
///
/// Beyond typing, it carries three things IRC users expect and notice the
/// absence of: command history on the arrow keys, tab completion of nicks,
/// and the control-code shortcuts that insert formatting inline.
class InputBox : public QLineEdit {
    Q_OBJECT

public:
    explicit InputBox(QWidget* parent = nullptr);

    /// Supplies the candidate nicks for tab completion. A callback rather
    /// than a list because membership changes constantly and the box should
    /// never hold a stale copy.
    void setCompletionSource(std::function<QStringList()> source);

    /// Appended after a completed nick at the start of a line. Defaults to
    /// ": " because that is what everyone else does and what bots parse.
    void setCompletionSuffix(QString suffix);

signals:
    void submitted(const QString& text);

    /// Ctrl+V with a picture on the clipboard rather than text. Pasting a
    /// screenshot is how most people share one, so it goes to the uploader
    /// instead of landing as nothing.
    void imagePasted(const QImage& image);

protected:
    void keyPressEvent(QKeyEvent* event) override;

    /// Tab completes a nick here, so it must not walk the focus chain.
    /// QWidget::event() spends Tab on focus navigation *before* it ever
    /// reaches keyPressEvent, which is why refusing it here is what makes
    /// completion work at all.
    bool focusNextPrevChild(bool next) override;

    /// Clears the pixels the box covers before the usual painting runs, so a
    /// translucent Base blends onto the desktop rather than onto the opaque
    /// backdrop of the MDI frame the window sits in.
    void paintEvent(QPaintEvent* event) override;

private:
    void submit();
    void recallHistory(int direction);
    void completeNick(bool backwards);
    void insertControlCode(char code);
    void resetCompletion();

    std::function<QStringList()> completionSource_;
    QString completionSuffix_ = QStringLiteral(": ");

    QStringList history_;
    /// Index into history_, or history_.size() when composing a fresh line.
    int historyIndex_ = 0;
    QString draft_;

    /// Tab completion cycles through matches, so it has to remember what it
    /// replaced in order to replace it again on the next press.
    bool completing_ = false;
    int completionStart_ = 0;
    int completionLength_ = 0;
    int completionIndex_ = 0;
    QStringList completionMatches_;
};

}  // namespace miracle::gui
