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
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QShortcut>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSizePolicy>
#include <QTabWidget>
#include <QTextStream>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "miracle/version.h"

namespace miracle::gui {

namespace {

/// Long enough that a burst of typing is one write, short enough that the
/// file is current by the time anyone alt-tabs to look at it.
constexpr int kSaveDelayMs = 1200;

/// Where ideas go. The project's own tracker: public, needs nothing but a
/// browser, and nothing leaves the machine until the user presses Submit
/// there and can read every word first.
constexpr auto kNewIssueUrl = "https://github.com/TheJonaz/miracleirc/issues/new";

/// Browsers and GitHub both stop somewhere around 8 KB of URL; past this the
/// list goes on the clipboard instead of into the address.
constexpr qsizetype kMaxUrlLength = 7000;

QByteArray encoded(const QString& value) {
    // Everything but the unreserved set: a '+' left bare would arrive as a
    // space, and an '&' would cut the body short.
    return QUrl::toPercentEncoding(value);
}

QString versionString() {
    return QString::fromUtf8(kVersionFull.data(), static_cast<qsizetype>(kVersionFull.size()));
}

}  // namespace

QString NotesWindow::filePath() {
    // Beside the configuration, where the logs go too: one place to back up,
    // and it follows XDG_CONFIG_HOME, so a test run cannot write over the
    // notes of a real one.
    const QDir base(QFileInfo(QSettings().fileName()).absolutePath());
    return base.filePath(QStringLiteral("notes.txt"));
}

QString NotesWindow::feedbackPath() {
    return QFileInfo(filePath()).absoluteDir().filePath(QStringLiteral("feedback.txt"));
}

QString NotesWindow::ideaUrl(const QStringList& ideas, bool* tooLong) {
    QString title;
    if (ideas.size() == 1) {
        title = ideas.front();
        if (title.size() > 80) {
            title = title.left(77) + QStringLiteral("...");
        }
        title = QStringLiteral("Idea: ") + title;
    } else {
        title = QStringLiteral("Ideas from Feedback (%1)").arg(ideas.size());
    }
    QString body;
    for (const QString& idea : ideas) {
        body += QStringLiteral("- ") + idea + QLatin1Char('\n');
    }
    body += QStringLiteral("\n_Sent from Feedback in MiracleIRC %1._\n")
                .arg(versionString());

    const auto build = [&title](const QString& text) {
        QByteArray url(kNewIssueUrl);
        url += "?labels=enhancement&title=" + encoded(title) + "&body=" + encoded(text);
        return QString::fromLatin1(url);
    };
    QString url = build(body);
    const bool overflow = url.size() > kMaxUrlLength;
    if (tooLong != nullptr) {
        *tooLong = overflow;
    }
    if (overflow) {
        url = build(QStringLiteral("(The list was too long for a link; it is on the "
                                   "clipboard. Paste it here.)\n"));
    }
    return url;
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
    status_->setWordWrap(true);

    // The feedback page: its own list, never the notes.
    auto* feedbackPage = new QWidget(this);
    auto* hint = new QLabel(tr("Ideas and suggestions for MiracleIRC. Write one, press Enter, "
                               "tick the ones you want to send. Your notes are never sent."),
                            feedbackPage);
    hint->setWordWrap(true);
    feedbackInput_ = new QLineEdit(feedbackPage);
    feedbackInput_->setPlaceholderText(tr("An idea or a suggestion..."));
    feedbackInput_->setClearButtonEnabled(true);
    connect(feedbackInput_, &QLineEdit::returnPressed, this, &NotesWindow::addFeedback);
    addButton_ = new QPushButton(tr("Add"), feedbackPage);
    connect(addButton_, &QPushButton::clicked, this, &NotesWindow::addFeedback);
    connect(feedbackInput_, &QLineEdit::textChanged, this, &NotesWindow::updateFeedbackButtons);

    feedback_ = new QListWidget(feedbackPage);
    feedback_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    feedback_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    feedback_->setToolTip(tr("Double-click or F2 to edit; Delete removes."));
    connect(feedback_, &QListWidget::itemChanged, this, &NotesWindow::feedbackChanged);
    connect(feedback_, &QListWidget::itemSelectionChanged, this,
            &NotesWindow::updateFeedbackButtons);
    auto* deleteKey = new QShortcut(QKeySequence::Delete, feedback_);
    deleteKey->setContext(Qt::WidgetShortcut);
    connect(deleteKey, &QShortcut::activated, this, &NotesWindow::removeFeedback);

    checkedCount_ = new QLabel(feedbackPage);
    removeButton_ = new QPushButton(tr("Remove"), feedbackPage);
    removeButton_->setToolTip(tr("Removes the highlighted lines (Delete)."));
    connect(removeButton_, &QPushButton::clicked, this, &NotesWindow::removeFeedback);
    sendButton_ = new QPushButton(tr("Send checked..."), feedbackPage);
    sendButton_->setToolTip(tr("Opens a new issue on the MiracleIRC tracker in your browser, "
                               "filled in. Nothing is sent until you press Submit there."));
    connect(sendButton_, &QPushButton::clicked, this, &NotesWindow::sendChecked);
    copyCheckedButton_ = new QPushButton(tr("Copy checked"), feedbackPage);
    connect(copyCheckedButton_, &QPushButton::clicked, this, &NotesWindow::copyChecked);
    uncheckButton_ = new QPushButton(tr("Uncheck all"), feedbackPage);
    connect(uncheckButton_, &QPushButton::clicked, this, &NotesWindow::uncheckAll);

    auto* inputRow = new QHBoxLayout;
    inputRow->addWidget(feedbackInput_, 1);
    inputRow->addWidget(addButton_);

    auto* feedbackButtons = new QHBoxLayout;
    feedbackButtons->addWidget(checkedCount_, 1);
    feedbackButtons->addWidget(removeButton_);
    feedbackButtons->addWidget(uncheckButton_);
    feedbackButtons->addWidget(copyCheckedButton_);
    feedbackButtons->addWidget(sendButton_);

    auto* feedbackLayout = new QVBoxLayout(feedbackPage);
    feedbackLayout->addWidget(hint);
    feedbackLayout->addLayout(inputRow);
    feedbackLayout->addWidget(feedback_, 1);
    feedbackLayout->addLayout(feedbackButtons);

    tabs_ = new QTabWidget(this);
    tabs_->addTab(editor_, tr("&Text"));
    tabs_->addTab(feedbackPage, tr("&Feedback"));

    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(kSaveDelayMs);
    connect(saveTimer_, &QTimer::timeout, this, &NotesWindow::save);
    connect(editor_, &QPlainTextEdit::textChanged, this, &NotesWindow::scheduleSave);

    auto* footer = new QHBoxLayout;
    footer->addWidget(pathLabel_, 1);
    footer->addWidget(copyButton);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs_, 1);
    layout->addLayout(footer);
    layout->addWidget(status_);

    load();

    QSettings settings;
    // The old checklist kept ticks of note lines here; the notes are not a
    // list any more.
    settings.remove(QStringLiteral("notes/checked"));
    loadFeedback();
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

void NotesWindow::loadFeedback() {
    const QSignalBlocker blocker(feedback_);
    feedback_->clear();
    QFile file(feedbackPath());
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&file);
        while (!in.atEnd()) {
            QString line = in.readLine().trimmed();
            bool checked = false;
            if (line.startsWith(QStringLiteral("- [x] "), Qt::CaseInsensitive)) {
                checked = true;
                line = line.mid(6);
            } else if (line.startsWith(QStringLiteral("- [ ] "))) {
                line = line.mid(6);
            }
            line = line.trimmed();
            if (!line.isEmpty()) {
                appendFeedback(line, checked);
            }
        }
    }
    updateFeedbackButtons();
}

void NotesWindow::saveFeedback() {
    const QString path = feedbackPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        status_->setText(tr("Could not write %1: %2").arg(path, file.errorString()));
        return;
    }
    QTextStream out(&file);
    for (int i = 0; i < feedback_->count(); ++i) {
        const QListWidgetItem* item = feedback_->item(i);
        out << (item->checkState() == Qt::Checked ? "- [x] " : "- [ ] ") << item->text()
            << '\n';
    }
}

QListWidgetItem* NotesWindow::appendFeedback(const QString& text, bool checked) {
    auto* item = new QListWidgetItem(text, feedback_);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable |
                   Qt::ItemIsEditable);
    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
    return item;
}

void NotesWindow::addFeedback() {
    // One line each: the file is one idea per line, and a newline pasted in
    // would split it in two on the next load.
    const QString text = feedbackInput_->text().simplified();
    if (text.isEmpty()) {
        return;
    }
    {
        const QSignalBlocker blocker(feedback_);
        // Ticked from the start: writing it down here is already saying it
        // is one to send.
        QListWidgetItem* item = appendFeedback(text, true);
        feedback_->setCurrentItem(item);
        feedback_->scrollToItem(item);
    }
    feedbackInput_->clear();
    saveFeedback();
    updateFeedbackButtons();
}

void NotesWindow::removeFeedback() {
    const QList<QListWidgetItem*> selected = feedback_->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    {
        const QSignalBlocker blocker(feedback_);
        qDeleteAll(selected);
    }
    saveFeedback();
    updateFeedbackButtons();
}

void NotesWindow::feedbackChanged(QListWidgetItem* item) {
    // An edit that empties a line removes it, as deleting the text would in
    // any other list.
    const QString text = item->text().simplified();
    if (text.isEmpty()) {
        const QSignalBlocker blocker(feedback_);
        delete item;
    } else {
        if (text != item->text()) {
            const QSignalBlocker blocker(feedback_);
            item->setText(text);
        }
        // A click on the box toggles it without selecting the row, which
        // left Remove greyed out under the line just touched. The row you
        // last did something to is the one Remove should mean.
        feedback_->setCurrentItem(item);
    }
    saveFeedback();
    updateFeedbackButtons();
}

QStringList NotesWindow::checkedIdeas() const {
    // In list order, once each.
    QStringList ideas;
    for (int i = 0; i < feedback_->count(); ++i) {
        const QListWidgetItem* item = feedback_->item(i);
        if (item->checkState() == Qt::Checked && !ideas.contains(item->text())) {
            ideas << item->text();
        }
    }
    return ideas;
}

void NotesWindow::updateFeedbackButtons() {
    const qsizetype n = checkedIdeas().size();
    addButton_->setEnabled(!feedbackInput_->text().trimmed().isEmpty());
    removeButton_->setEnabled(!feedback_->selectedItems().isEmpty());
    checkedCount_->setText(n == 0 ? tr("Nothing checked") : tr("%n checked", nullptr, int(n)));
    sendButton_->setEnabled(n > 0);
    copyCheckedButton_->setEnabled(n > 0);
    uncheckButton_->setEnabled(n > 0);
}

void NotesWindow::sendChecked() {
    const QStringList ideas = checkedIdeas();
    if (ideas.isEmpty()) {
        return;
    }
    QString list;
    for (const QString& idea : ideas) {
        list += QStringLiteral("- ") + idea + QLatin1Char('\n');
    }
    QMessageBox box(QMessageBox::Question, tr("Send ideas"),
                    tr("Send %n idea(s) to the MiracleIRC developer?", nullptr,
                       int(ideas.size())),
                    QMessageBox::NoButton, this);
    box.setInformativeText(
        tr("Your browser opens a new issue on the public MiracleIRC tracker on GitHub, "
           "already filled in. You can read and change it there; nothing is sent until "
           "you press Submit. It needs a GitHub account."));
    box.setDetailedText(list);
    QPushButton* open = box.addButton(tr("Open in browser"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(open);
    box.exec();
    if (box.clickedButton() != open) {
        return;
    }
    bool tooLong = false;
    const QString url = ideaUrl(ideas, &tooLong);
    if (tooLong) {
        // Too long for a link: the list goes by clipboard instead.
        QApplication::clipboard()->setText(list);
    }
    if (QDesktopServices::openUrl(QUrl(url, QUrl::StrictMode))) {
        status_->setText(tooLong ? tr("Opened in your browser; the list is on the clipboard "
                                      "to paste. Press Submit there to send.")
                                 : tr("Opened in your browser. Press Submit there to send; "
                                      "uncheck them here once you have."));
    } else {
        QApplication::clipboard()->setText(list);
        status_->setText(tr("No browser could be opened. The list is on the clipboard."));
    }
}

void NotesWindow::copyChecked() {
    QString list;
    for (const QString& idea : checkedIdeas()) {
        list += QStringLiteral("- ") + idea + QLatin1Char('\n');
    }
    QApplication::clipboard()->setText(list);
    status_->setText(tr("Checked lines copied to the clipboard."));
}

void NotesWindow::uncheckAll() {
    {
        const QSignalBlocker blocker(feedback_);
        for (int i = 0; i < feedback_->count(); ++i) {
            feedback_->item(i)->setCheckState(Qt::Unchecked);
        }
    }
    saveFeedback();
    updateFeedbackButtons();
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
