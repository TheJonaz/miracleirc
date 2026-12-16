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
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSizePolicy>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCursor>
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

constexpr int kLineRole = Qt::UserRole;
constexpr int kKeyRole = Qt::UserRole + 1;

/// A note line as it is shown and sent: without the list marker it was typed
/// with, since the checkbox is the marker now.
QString ideaText(const QString& line) {
    QString text = line.trimmed();
    for (const QString& marker : {QStringLiteral("- [ ] "), QStringLiteral("- [x] "),
                                  QStringLiteral("- [X] "), QStringLiteral("- "),
                                  QStringLiteral("* "), QStringLiteral("• ")}) {
        if (text.startsWith(marker)) {
            text = text.mid(marker.size()).trimmed();
            break;
        }
    }
    return text;
}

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

QString NotesWindow::ideaUrl(const QStringList& ideas, bool* tooLong) {
    QString title;
    if (ideas.size() == 1) {
        title = ideas.front();
        if (title.size() > 80) {
            title = title.left(77) + QStringLiteral("...");
        }
        title = QStringLiteral("Idea: ") + title;
    } else {
        title = QStringLiteral("Ideas from Notes (%1)").arg(ideas.size());
    }
    QString body;
    for (const QString& idea : ideas) {
        body += QStringLiteral("- ") + idea + QLatin1Char('\n');
    }
    body += QStringLiteral("\n_Sent from the Notes checklist in MiracleIRC %1._\n")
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

    // The checklist page.
    auto* checklistPage = new QWidget(this);
    auto* hint = new QLabel(tr("Every line of your notes, with a box. Tick the ones that "
                               "are ideas or suggestions for MiracleIRC and send them."),
                            checklistPage);
    hint->setWordWrap(true);
    checklist_ = new QListWidget(checklistPage);
    checklist_->setToolTip(tr("Double-click a line to edit it in the notes."));
    connect(checklist_, &QListWidget::itemChanged, this, &NotesWindow::checklistItemChanged);
    connect(checklist_, &QListWidget::itemDoubleClicked, this, &NotesWindow::jumpToLine);

    checkedCount_ = new QLabel(checklistPage);
    sendButton_ = new QPushButton(tr("Send checked as ideas..."), checklistPage);
    sendButton_->setToolTip(tr("Opens a new issue on the MiracleIRC tracker in your browser, "
                               "filled in. Nothing is sent until you press Submit there."));
    connect(sendButton_, &QPushButton::clicked, this, &NotesWindow::sendChecked);
    copyCheckedButton_ = new QPushButton(tr("Copy checked"), checklistPage);
    connect(copyCheckedButton_, &QPushButton::clicked, this, &NotesWindow::copyChecked);
    uncheckButton_ = new QPushButton(tr("Uncheck all"), checklistPage);
    connect(uncheckButton_, &QPushButton::clicked, this, &NotesWindow::uncheckAll);

    auto* checklistButtons = new QHBoxLayout;
    checklistButtons->addWidget(checkedCount_, 1);
    checklistButtons->addWidget(uncheckButton_);
    checklistButtons->addWidget(copyCheckedButton_);
    checklistButtons->addWidget(sendButton_);

    auto* checklistLayout = new QVBoxLayout(checklistPage);
    checklistLayout->addWidget(hint);
    checklistLayout->addWidget(checklist_, 1);
    checklistLayout->addLayout(checklistButtons);

    tabs_ = new QTabWidget(this);
    tabs_->addTab(editor_, tr("&Text"));
    tabs_->addTab(checklistPage, tr("&Checklist"));
    // Built when it is looked at: the text is the one source, and rebuilding
    // on every keystroke would only be thrown away.
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        if (index == 1) {
            rebuildChecklist();
        }
    });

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
    checked_ = settings.value(QStringLiteral("notes/checked")).toStringList();
    updateChecklistButtons();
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

void NotesWindow::rebuildChecklist() {
    const QSignalBlocker blocker(checklist_);
    checklist_->clear();
    QStringList stillThere;
    const QStringList lines = editor_->toPlainText().split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i) {
        const QString text = ideaText(lines.at(i));
        if (text.isEmpty()) {
            continue;
        }
        auto* item = new QListWidgetItem(text, checklist_);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        const bool on = checked_.contains(text);
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        item->setData(kLineRole, i);
        item->setData(kKeyRole, text);
        if (on && !stillThere.contains(text)) {
            stillThere << text;
        }
    }
    // A ticked line that was since edited or deleted is not ticked any more;
    // forgetting it keeps the setting from growing without end.
    if (stillThere != checked_) {
        checked_ = stillThere;
        QSettings().setValue(QStringLiteral("notes/checked"), checked_);
    }
    if (checklist_->count() == 0) {
        auto* empty = new QListWidgetItem(tr("No notes yet. Write one line per idea on the "
                                             "Text tab."),
                                          checklist_);
        empty->setFlags(Qt::NoItemFlags);
    }
    updateChecklistButtons();
}

void NotesWindow::checklistItemChanged(QListWidgetItem* item) {
    const QString key = item->data(kKeyRole).toString();
    if (key.isEmpty()) {
        return;
    }
    const bool on = item->checkState() == Qt::Checked;
    checked_.removeAll(key);
    if (on) {
        checked_ << key;
    }
    // The same line written twice is one idea; keep the copies in step.
    const QSignalBlocker blocker(checklist_);
    for (int i = 0; i < checklist_->count(); ++i) {
        QListWidgetItem* other = checklist_->item(i);
        if (other != item && other->data(kKeyRole).toString() == key) {
            other->setCheckState(item->checkState());
        }
    }
    QSettings().setValue(QStringLiteral("notes/checked"), checked_);
    updateChecklistButtons();
}

void NotesWindow::jumpToLine(QListWidgetItem* item) {
    if (item->data(kKeyRole).toString().isEmpty()) {
        return;
    }
    const QTextBlock block = editor_->document()->findBlockByNumber(item->data(kLineRole).toInt());
    if (!block.isValid()) {
        return;
    }
    tabs_->setCurrentIndex(0);
    QTextCursor cursor(block);
    cursor.movePosition(QTextCursor::EndOfBlock);
    editor_->setTextCursor(cursor);
    editor_->setFocus();
}

QStringList NotesWindow::checkedIdeas() const {
    // In the order they stand in the notes, once each.
    QStringList ideas;
    for (int i = 0; i < checklist_->count(); ++i) {
        const QListWidgetItem* item = checklist_->item(i);
        const QString key = item->data(kKeyRole).toString();
        if (!key.isEmpty() && item->checkState() == Qt::Checked && !ideas.contains(key)) {
            ideas << key;
        }
    }
    return ideas;
}

void NotesWindow::updateChecklistButtons() {
    const qsizetype n = checked_.size();
    checkedCount_->setText(n == 0 ? tr("Nothing checked") : tr("%n checked", nullptr, int(n)));
    sendButton_->setEnabled(n > 0);
    copyCheckedButton_->setEnabled(n > 0);
    uncheckButton_->setEnabled(n > 0);
}

void NotesWindow::sendChecked() {
    rebuildChecklist();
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
    rebuildChecklist();
    QString list;
    for (const QString& idea : checkedIdeas()) {
        list += QStringLiteral("- ") + idea + QLatin1Char('\n');
    }
    QApplication::clipboard()->setText(list);
    status_->setText(tr("Checked lines copied to the clipboard."));
}

void NotesWindow::uncheckAll() {
    checked_.clear();
    QSettings().setValue(QStringLiteral("notes/checked"), checked_);
    rebuildChecklist();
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
