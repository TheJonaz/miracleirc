// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/settingsdialog.h"

#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace miracle::gui {

SettingsDialog::SettingsDialog(QWidget* parent, const QString& currentTheme)
    : QDialog(parent), initialTheme_(currentTheme) {
    setWindowTitle(tr("Settings"));

    // The pages, in a stack the category tree switches between.
    stack_ = new QStackedWidget(this);
    QWidget* themesPage = buildThemesPage(currentTheme);
    QWidget* identPage = buildIdentPage();
    stack_->addWidget(themesPage);
    stack_->addWidget(identPage);

    // The category tree on the left, grouped the way mIRC groups these: the
    // ident daemon lives under Connect, the colours under Display.
    auto* tree = new QTreeWidget(this);
    tree->setHeaderHidden(true);
    tree->setColumnCount(1);
    tree->setFixedWidth(150);
    tree->setRootIsDecorated(true);

    auto* connectNode = new QTreeWidgetItem(tree, {tr("Connect")});
    auto* identItem = new QTreeWidgetItem(connectNode, {tr("Identd")});
    identItem->setData(0, Qt::UserRole, stack_->indexOf(identPage));

    auto* displayNode = new QTreeWidgetItem(tree, {tr("Display")});
    auto* themesItem = new QTreeWidgetItem(displayNode, {tr("Themes")});
    themesItem->setData(0, Qt::UserRole, stack_->indexOf(themesPage));

    tree->expandAll();
    connect(tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
                if (item == nullptr) {
                    return;
                }
                const QVariant page = item->data(0, Qt::UserRole);
                if (page.isValid()) {
                    stack_->setCurrentIndex(page.toInt());
                } else if (item->childCount() > 0) {
                    // A category header: show its first page rather than a blank.
                    item->setExpanded(true);
                    const QVariant first = item->child(0)->data(0, Qt::UserRole);
                    if (first.isValid()) {
                        stack_->setCurrentIndex(first.toInt());
                    }
                }
            });
    tree->setCurrentItem(themesItem);  // open on Themes

    auto* categoryLabel = new QLabel(tr("Category:"), this);
    auto* leftColumn = new QVBoxLayout;
    leftColumn->setContentsMargins(0, 0, 0, 0);
    leftColumn->addWidget(categoryLabel);
    leftColumn->addWidget(tree, 1);

    auto* body = new QHBoxLayout;
    body->addLayout(leftColumn);
    body->addWidget(stack_, 1);

    // OK / Cancel / Help, as mIRC has them. OK keeps a live theme change;
    // Cancel puts the theme back to what it was when the dialog opened.
    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::cancel);
    connect(buttons, &QDialogButtonBox::helpRequested, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://miracle.thern.io")));
    });

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);
    resize(560, 440);

    refresh();
}

void SettingsDialog::cancel() {
    // Undo a theme picked live in this session, then close.
    emit themeChosen(initialTheme_);
    reject();
}

QWidget* SettingsDialog::buildThemesPage(const QString& currentTheme) {
    auto* page = new QWidget(this);

    auto* group = new QGroupBox(tr("Theme"), page);
    auto* blurb = new QLabel(
        tr("The colours of the chat and the member list. mIRC is black on white with "
           "the classic sixteen; Neon is bright white on midnight blue with electric "
           "accents; Dark and Light are this client's own."),
        group);
    blurb->setWordWrap(true);

    // Ordered pairs so the choice persisted as a short name maps back to a
    // button, and the label a person reads sits next to it.
    struct Choice {
        QString id;
        QString label;
    };
    static const Choice kChoices[] = {
        {QStringLiteral("dark"), tr("Dark")},
        {QStringLiteral("light"), tr("Light")},
        {QStringLiteral("mirc"), tr("mIRC")},
        {QStringLiteral("neon"), tr("Neon")},
    };

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addSpacing(6);
    for (const Choice& choice : kChoices) {
        auto* button = new QRadioButton(choice.label, group);
        button->setChecked(choice.id == currentTheme);
        const QString id = choice.id;
        connect(button, &QRadioButton::toggled, this, [this, id](bool on) {
            if (on) {
                emit themeChosen(id);
            }
        });
        groupLayout->addWidget(button);
    }

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addStretch();
    return page;
}

QWidget* SettingsDialog::buildIdentPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Ident (RFC 1413)"), page);

    auto* blurb = new QLabel(
        tr("Most IRC networks ask port 113 who is connecting, and prefix your user name "
           "with ~ when nothing answers. The answer comes from a system daemon rather "
           "than from MiracleIRC, because port 113 is privileged and a chat client "
           "should not be."),
        group);
    blurb->setWordWrap(true);

    summary_ = new QLabel(group);
    summary_->setTextFormat(Qt::RichText);
    detail_ = new QLabel(group);
    detail_->setEnabled(false);
    detail_->setWordWrap(true);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    progress_ = new QLabel(group);
    progress_->setWordWrap(true);
    progress_->hide();

    enable_ = new QPushButton(group);
    install_ = new QPushButton(tr("Install oidentd..."), group);
    refresh_ = new QPushButton(tr("Re-check"), group);

    connect(refresh_, &QPushButton::clicked, this, &SettingsDialog::refresh);
    connect(enable_, &QPushButton::clicked, this, [this]() {
        const bool turningOn = !status_.unitActive;
        const QStringList command = turningOn ? identdEnableCommand(status_)
                                              : identdDisableCommand(status_);
        runPrivileged(command, turningOn ? tr("Enabling %1...").arg(status_.unit)
                                         : tr("Disabling %1...").arg(status_.unit));
    });
    connect(install_, &QPushButton::clicked, this,
            [this]() { runPrivileged(identdInstallCommand(), tr("Installing oidentd...")); });

    auto* buttonRow = new QHBoxLayout;
    buttonRow->addWidget(enable_);
    buttonRow->addWidget(install_);
    buttonRow->addWidget(refresh_);
    buttonRow->addStretch();

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addSpacing(6);
    groupLayout->addWidget(summary_);
    groupLayout->addWidget(detail_);
    groupLayout->addWidget(progress_);
    groupLayout->addSpacing(4);
    groupLayout->addLayout(buttonRow);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addStretch();
    return page;
}

void SettingsDialog::refresh() {
    status_ = probeIdentd();

    if (status_.answering()) {
        summary_->setText(tr("<b>Answering.</b> Something is listening on port 113, so "
                             "servers will see <b>%1</b> rather than ~%1.")
                              .arg(status_.identUser));
    } else if (status_.installed) {
        summary_->setText(tr("<b>Installed but not answering.</b> Servers will see "
                             "<b>~%1</b>.")
                              .arg(status_.identUser));
    } else {
        summary_->setText(tr("<b>No ident daemon installed.</b> Servers will see "
                             "<b>~%1</b>.")
                              .arg(status_.identUser));
    }

    QStringList facts;
    if (status_.installed) {
        facts.append(status_.version.isEmpty() ? status_.program
                                               : tr("%1 — %2").arg(status_.program,
                                                                   status_.version));
        if (status_.unitKnown) {
            facts.append(tr("%1: %2, %3")
                             .arg(status_.unit,
                                  status_.unitEnabled ? tr("enabled at boot")
                                                      : tr("not enabled at boot"),
                                  status_.unitActive ? tr("running") : tr("stopped")));
        } else {
            facts.append(tr("no systemd unit found — started some other way, or not at all"));
        }
    }
    detail_->setText(facts.join(QStringLiteral("\n")));
    detail_->setVisible(!facts.isEmpty());

    const bool busy = running_ != nullptr;
    install_->setVisible(!status_.installed);
    install_->setEnabled(!busy && !identdInstallCommand().isEmpty());
    enable_->setVisible(status_.installed && status_.unitKnown);
    enable_->setEnabled(!busy);
    enable_->setText(status_.unitActive ? tr("Turn off") : tr("Turn on"));
    refresh_->setEnabled(!busy);
}

void SettingsDialog::runPrivileged(const QStringList& command, const QString& runningText) {
    if (running_ != nullptr || command.isEmpty()) {
        return;
    }

    // Shown in full: the user is about to be asked for a root password by a
    // chat client, and is entitled to know exactly what it will run.
    progress_->setText(tr("%1\n$ %2").arg(runningText, command.join(QLatin1Char(' '))));
    progress_->show();

    // The process is captured rather than read back off the member, because
    // errorOccurred and finished both fire for a command that never started
    // and whichever runs second must find the work already done.
    auto* process = new QProcess(this);
    running_ = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus) {
        if (running_ != process) {
            return;
        }
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        running_ = nullptr;

        if (code == 0) {
            progress_->setText(tr("Done."));
        } else if (code == 126 || code == 127) {
            // pkexec's own codes for "dismissed" and "not authorised".
            progress_->setText(tr("Cancelled — nothing was changed."));
        } else {
            progress_->setText(tr("Failed (exit %1).%2")
                                   .arg(code)
                                   .arg(output.isEmpty() ? QString()
                                                         : QStringLiteral("\n") + output));
        }
        refresh();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError) {
        if (running_ != process) {
            return;
        }
        progress_->setText(tr("Could not run pkexec. Run the command above yourself."));
        process->deleteLater();
        running_ = nullptr;
        refresh();
    });

    process->start(command.first(), command.mid(1));
    refresh();
}

}  // namespace miracle::gui
