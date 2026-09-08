// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/settingsdialog.h"

#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace miracle::gui {

SettingsDialog::SettingsDialog(QWidget* parent, const QString& currentTheme)
    : QDialog(parent) {
    setWindowTitle(tr("Settings"));

    auto* tabs = new QTabWidget(this);
    tabs->addTab(buildThemesTab(currentTheme), tr("Themes"));
    tabs->addTab(buildIdentTab(), tr("Ident"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs);
    layout->addWidget(buttons);
    setMinimumWidth(520);

    refresh();
}

QWidget* SettingsDialog::buildThemesTab(const QString& currentTheme) {
    auto* tab = new QWidget(this);

    auto* blurb = new QLabel(
        tr("The colours of the chat and the member list. mIRC is black on white with "
           "the classic sixteen; Dark and Light are this client's own."),
        tab);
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
    };

    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(blurb);
    layout->addSpacing(6);

    for (const Choice& choice : kChoices) {
        auto* button = new QRadioButton(choice.label, tab);
        button->setChecked(choice.id == currentTheme);
        const QString id = choice.id;
        connect(button, &QRadioButton::toggled, this, [this, id](bool on) {
            if (on) {
                emit themeChosen(id);
            }
        });
        layout->addWidget(button);
    }
    layout->addStretch();
    return tab;
}

QWidget* SettingsDialog::buildIdentTab() {
    auto* tab = new QWidget(this);

    auto* blurb = new QLabel(
        tr("Most IRC networks ask port 113 who is connecting, and prefix your user name "
           "with ~ when nothing answers. The answer comes from a system daemon rather "
           "than from MiracleIRC, because port 113 is privileged and a chat client "
           "should not be."),
        tab);
    blurb->setWordWrap(true);

    summary_ = new QLabel(tab);
    summary_->setTextFormat(Qt::RichText);
    detail_ = new QLabel(tab);
    detail_->setEnabled(false);
    detail_->setWordWrap(true);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    progress_ = new QLabel(tab);
    progress_->setWordWrap(true);
    progress_->hide();

    enable_ = new QPushButton(tab);
    install_ = new QPushButton(tr("Install oidentd..."), tab);
    refresh_ = new QPushButton(tr("Re-check"), tab);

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

    auto* layout = new QVBoxLayout(tab);
    layout->addWidget(blurb);
    layout->addSpacing(6);
    layout->addWidget(summary_);
    layout->addWidget(detail_);
    layout->addWidget(progress_);
    layout->addSpacing(4);
    layout->addLayout(buttonRow);
    layout->addStretch();
    return tab;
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
