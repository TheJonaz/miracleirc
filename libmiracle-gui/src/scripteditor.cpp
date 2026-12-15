// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/scripteditor.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QUrl>
#include <QVBoxLayout>

namespace miracle::gui {

namespace {

/// What a new script starts as: enough to show the shape of the language,
/// and nothing that acts on anyone until it is edited to.
QString scriptTemplate(const QString& name) {
    return QStringLiteral(
               "; %1 — a MiracleIRC script.\n"
               ";\n"
               "; An alias is a command of your own: type /hello bob\n"
               "; An event runs when something happens on IRC.\n"
               "; The wiki has the whole language: https://miracle.thern.io/wiki/#scripting\n"
               "\n"
               "alias hello {\n"
               "  echo -a Hello $iif($1, $1, $me) $+ !\n"
               "}\n"
               "\n"
               "; Take away the ; in front of each line to make the bot answer !hi:\n"
               "; on *:TEXT:!hi*:#:{\n"
               ";   msg $chan Hi $nick!\n"
               "; }\n")
        .arg(name);
}

}  // namespace

ScriptEditor::ScriptEditor(QString folder, Actions actions, QWidget* parent)
    : QDialog(parent), folder_(std::move(folder)), actions_(std::move(actions)) {
    setWindowTitle(tr("Scripts"));
    setAttribute(Qt::WA_DeleteOnClose);

    list_ = new QListWidget(this);
    list_->setMinimumWidth(160);

    text_ = new QPlainTextEdit(this);
    text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setTabStopDistance(text_->fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 2);
    text_->setPlaceholderText(tr("Choose a script on the left, or make a new one."));

    auto* splitter = new QSplitter(this);
    splitter->addWidget(list_);
    splitter->addWidget(text_);
    splitter->setStretchFactor(1, 1);

    message_ = new QLabel(this);
    message_->setWordWrap(true);
    message_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* newButton = new QPushButton(tr("&New..."), this);
    saveButton_ = new QPushButton(tr("&Save"), this);
    loadButton_ = new QPushButton(tr("Save and &load"), this);
    unloadButton_ = new QPushButton(tr("&Unload"), this);
    auto* folderButton = new QPushButton(tr("Open &folder"), this);
    auto* closeButton = new QPushButton(tr("Close"), this);
    for (QPushButton* b : {newButton, saveButton_, loadButton_, unloadButton_, folderButton, closeButton}) {
        b->setAutoDefault(false);
    }

    connect(newButton, &QPushButton::clicked, this, &ScriptEditor::newScript);
    connect(saveButton_, &QPushButton::clicked, this, [this]() { save(); });
    connect(loadButton_, &QPushButton::clicked, this, &ScriptEditor::saveAndLoad);
    connect(unloadButton_, &QPushButton::clicked, this, &ScriptEditor::unloadCurrent);
    connect(folderButton, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder_));
    });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
    auto* saveKey = new QShortcut(QKeySequence::Save, this);
    connect(saveKey, &QShortcut::activated, this, [this]() { save(); });

    connect(text_->document(), &QTextDocument::modificationChanged, this,
            [this](bool) { updateButtons(); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* item, QListWidgetItem* previous) {
                if (switching_ || item == nullptr) {
                    return;
                }
                const QString path = item->data(Qt::UserRole).toString();
                if (path == current_) {
                    return;
                }
                if (!settleChanges()) {
                    // Stay where we were.
                    switching_ = true;
                    list_->setCurrentItem(previous);
                    switching_ = false;
                    return;
                }
                openScript(path);
            });

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(newButton);
    buttons->addWidget(saveButton_);
    buttons->addWidget(loadButton_);
    buttons->addWidget(unloadButton_);
    buttons->addStretch();
    buttons->addWidget(folderButton);
    buttons->addWidget(closeButton);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(message_);
    layout->addLayout(buttons);
    resize(820, 560);

    refreshList();
    if (list_->count() > 0) {
        list_->setCurrentRow(0);
    }
    updateButtons();
}

void ScriptEditor::refreshList() {
    switching_ = true;
    list_->clear();
    const QFileInfoList files =
        QDir(folder_).entryInfoList({QStringLiteral("*.mrc"), QStringLiteral("*.ini")}, QDir::Files,
                                    QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& file : files) {
        const QString path = file.absoluteFilePath();
        const bool loaded = actions_.isLoaded && actions_.isLoaded(path);
        auto* item = new QListWidgetItem(loaded ? tr("%1  (loaded)").arg(file.fileName())
                                                : file.fileName(),
                                         list_);
        item->setData(Qt::UserRole, path);
        QFont font = item->font();
        font.setBold(loaded);
        item->setFont(font);
        if (path == current_) {
            list_->setCurrentItem(item);
        }
    }
    switching_ = false;
}

void ScriptEditor::openScript(const QString& path) {
    if (path != current_ && !settleChanges()) {
        return;
    }
    current_ = path;
    QFile file(path);
    QString content;
    if (file.open(QIODevice::ReadOnly)) {
        content = QString::fromUtf8(file.read(4 * 1024 * 1024));
    }
    text_->setPlainText(content);
    text_->document()->setModified(false);
    setWindowTitle(tr("Scripts — %1").arg(QFileInfo(path).fileName()));
    refreshList();
    showMessage(QString());
    updateButtons();
}

void ScriptEditor::newScript() {
    if (!settleChanges()) {
        return;
    }
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("New script"), tr("Name:"), QLineEdit::Normal,
                                         QStringLiteral("myscript.mrc"), &ok)
                       .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    // A name, not a path: it lives in the scripts folder.
    name = QFileInfo(name).fileName();
    if (!name.contains(QLatin1Char('.'))) {
        name += QStringLiteral(".mrc");
    }
    const QString path = QDir(folder_).filePath(name);
    if (QFileInfo::exists(path)) {
        openScript(path);
        return;
    }
    current_ = path;
    text_->setPlainText(scriptTemplate(name));
    text_->document()->setModified(true);
    save();
    refreshList();
}

bool ScriptEditor::save() {
    if (current_.isEmpty()) {
        return false;
    }
    QDir().mkpath(folder_);
    QSaveFile file(current_);
    if (!file.open(QIODevice::WriteOnly) || file.write(text_->toPlainText().toUtf8()) < 0 ||
        !file.commit()) {
        showMessage(tr("Could not save %1: %2").arg(current_, file.errorString()), true);
        return false;
    }
    text_->document()->setModified(false);
    showMessage(tr("Saved."));
    updateButtons();
    return true;
}

void ScriptEditor::saveAndLoad() {
    if (current_.isEmpty() || !save() || !actions_.load) {
        return;
    }
    const QStringList problems = actions_.load(current_);
    if (problems.isEmpty()) {
        showMessage(tr("Saved and loaded."));
    } else {
        showMessage(problems.join(QLatin1Char('\n')), true);
    }
    refreshList();
    updateButtons();
}

void ScriptEditor::unloadCurrent() {
    if (current_.isEmpty() || !actions_.unload) {
        return;
    }
    actions_.unload(current_);
    showMessage(tr("Unloaded."));
    refreshList();
    updateButtons();
}

bool ScriptEditor::settleChanges() {
    if (current_.isEmpty() || !text_->document()->isModified()) {
        return true;
    }
    const auto answer = QMessageBox::question(
        this, tr("Unsaved changes"),
        tr("%1 has changes that are not saved.").arg(QFileInfo(current_).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return save();
    }
    return answer == QMessageBox::Discard;
}

void ScriptEditor::showMessage(const QString& text, bool error) {
    message_->setText(text);
    message_->setStyleSheet(error ? QStringLiteral("color: #d04040;") : QString());
}

void ScriptEditor::updateButtons() {
    const bool any = !current_.isEmpty();
    const bool loaded = any && actions_.isLoaded && actions_.isLoaded(current_);
    saveButton_->setEnabled(any && text_->document()->isModified());
    loadButton_->setEnabled(any);
    loadButton_->setText(loaded ? tr("Save and re&load") : tr("Save and &load"));
    unloadButton_->setEnabled(loaded);
    text_->setReadOnly(!any);
}

void ScriptEditor::closeEvent(QCloseEvent* event) {
    if (!settleChanges()) {
        event->ignore();
        return;
    }
    event->accept();
}

}  // namespace miracle::gui
