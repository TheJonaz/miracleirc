// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/noteswindow.h"

#include <QApplication>
#include <QClipboard>
#include <QHideEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSizePolicy>
#include <QTextStream>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace miracle::gui {

namespace {

/// Long enough that a burst of typing is one write, short enough that the
/// file is current by the time anyone alt-tabs to look at it.
constexpr int kSaveDelayMs = 1200;

}  // namespace

QString NotesWindow::filePath() {
    // Beside the configuration, where the logs go too: one place to back up,
    // and it follows XDG_CONFIG_HOME, so a test run cannot write over the
    // notes of a real one.
    const QDir base(QFileInfo(QSettings().fileName()).absolutePath());
    return base.filePath(QStringLiteral("notes.txt"));
}

NotesWindow::NotesWindow(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Notes"));
    setSizeGripEnabled(true);
    resize(560, 460);

    editor_ = new QPlainTextEdit(this);
    editor_->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    editor_->setTabChangesFocus(false);
    editor_->setPlaceholderText(tr("Anything worth keeping: a nick, a command, "
                                   "a line you want to come back to."));

    // A link rather than a label: clicking opens the file in whatever the
    // desktop uses for text, and the button beside it puts the bare path on
    // the clipboard — which is the form you want when pasting it to someone
    // else, since a file:// URL is not a path.
    pathLabel_ = new QLabel(this);
    pathLabel_->setTextFormat(Qt::RichText);
    pathLabel_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    pathLabel_->setToolTip(tr("Open %1").arg(filePath()));
    // A path is long, and a label would otherwise hold the whole window open
    // at its width — 900px for a window that wants to be 560. It takes what
    // room there is and clips the rest; the tooltip and the button beside it
    // still give the whole thing.
    pathLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    pathLabel_->setText(QStringLiteral("<a href=\"%1\">%2</a>")
                            .arg(QUrl::fromLocalFile(filePath()).toString(),
                                 filePath().toHtmlEscaped()));
    connect(pathLabel_, &QLabel::linkActivated, this,
            [](const QString& link) { QDesktopServices::openUrl(QUrl(link)); });

    auto* copyButton = new QPushButton(tr("Copy path"), this);
    copyButton->setToolTip(tr("Puts the path on the clipboard, ready to paste."));
    connect(copyButton, &QPushButton::clicked, this, &NotesWindow::copyPath);

    status_ = new QLabel(this);
    status_->setEnabled(false);

    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(kSaveDelayMs);
    connect(saveTimer_, &QTimer::timeout, this, &NotesWindow::save);
    connect(editor_, &QPlainTextEdit::textChanged, this, &NotesWindow::scheduleSave);

    auto* footer = new QHBoxLayout;
    footer->addWidget(pathLabel_, 1);
    footer->addWidget(copyButton);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(editor_, 1);
    layout->addLayout(footer);
    layout->addWidget(status_);

    load();

    QSettings settings;
    const QByteArray geometry = settings.value(QStringLiteral("notes/geometry")).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    }
}

void NotesWindow::setTheme(const Theme& theme) {
    editor_->setFont(theme.font);
    QPalette palette = editor_->palette();
    palette.setColor(QPalette::Base, theme.background);
    palette.setColor(QPalette::Text, theme.foreground);
    palette.setColor(QPalette::PlaceholderText, theme.dim);
    editor_->setPalette(palette);
}

void NotesWindow::load() {
    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        status_->setText(tr("New file — it is written the moment you type."));
        return;
    }
    QTextStream in(&file);
    // setPlainText fires textChanged, which would schedule a save of what was
    // just read; harmless, but the blocker keeps the status line honest.
    const QSignalBlocker blocker(editor_);
    editor_->setPlainText(in.readAll());
    status_->setText(tr("Loaded %1").arg(QFileInfo(file).lastModified().toString(
        QStringLiteral("yyyy-MM-dd HH:mm"))));
}

void NotesWindow::scheduleSave() {
    dirty_ = true;
    status_->setText(tr("Unsaved changes…"));
    saveTimer_->start();
}

void NotesWindow::save() {
    if (!dirty_) {
        return;
    }
    const QString path = filePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        status_->setText(tr("Could not write %1: %2").arg(path, file.errorString()));
        return;
    }
    QTextStream out(&file);
    out << editor_->toPlainText();
    out.flush();
    if (file.error() != QFile::NoError) {
        status_->setText(tr("Could not write %1: %2").arg(path, file.errorString()));
        return;
    }
    dirty_ = false;
    status_->setText(tr("Saved %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
}

void NotesWindow::copyPath() {
    QApplication::clipboard()->setText(filePath());
    status_->setText(tr("Path copied to the clipboard."));
}

void NotesWindow::hideEvent(QHideEvent* event) {
    // A spontaneous hide is the window manager minimising or switching
    // desktop, not the user putting the window away; its geometry then is not
    // one to come back to.
    if (!event->spontaneous()) {
        saveTimer_->stop();
        save();
        QSettings().setValue(QStringLiteral("notes/geometry"), saveGeometry());
    }
    QDialog::hideEvent(event);
}

}  // namespace miracle::gui
