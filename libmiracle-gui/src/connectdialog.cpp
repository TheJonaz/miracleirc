// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/connectdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace miracle::gui {

ConnectDialog::ConnectDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Connect"));

    host_ = new QLineEdit(QStringLiteral("irc.libera.chat"), this);
    host_->setMinimumWidth(240);

    port_ = new QSpinBox(this);
    port_->setRange(1, 65535);
    port_->setValue(kTlsPort);

    tls_ = new QCheckBox(tr("Use TLS"), this);
    tls_->setChecked(true);

    auto* form = new QFormLayout;
    form->addRow(tr("Server:"), host_);
    form->addRow(tr("Port:"), port_);
    form->addRow(QString(), tls_);

    auto* buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);

    connect(tls_, &QCheckBox::toggled, this, [this](bool on) {
        // Only move a port the user has left at the other mode's default —
        // a port they typed themselves is theirs to keep.
        if (on && port_->value() == kPlainPort) {
            port_->setValue(kTlsPort);
        } else if (!on && port_->value() == kTlsPort) {
            port_->setValue(kPlainPort);
        }
    });

    connect(host_, &QLineEdit::textChanged, this, [this, buttons](const QString& text) {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!text.trimmed().isEmpty());
    });
}

QString ConnectDialog::host() const {
    return host_->text().trimmed();
}

std::uint16_t ConnectDialog::port() const {
    return static_cast<std::uint16_t>(port_->value());
}

bool ConnectDialog::useTls() const {
    return tls_->isChecked();
}

void ConnectDialog::setHost(const QString& host) {
    host_->setText(host);
}

void ConnectDialog::setPort(std::uint16_t port) {
    port_->setValue(port);
}

void ConnectDialog::setUseTls(bool useTls) {
    tls_->setChecked(useTls);
}

}  // namespace miracle::gui
