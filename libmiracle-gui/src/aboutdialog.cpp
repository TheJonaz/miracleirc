// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/aboutdialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSslSocket>
#include <QVBoxLayout>

#include "miracle/version.h"

namespace miracle::gui {
namespace {

QString versionText() {
    return QString::fromUtf8(kVersionFull.data());
}

/// The lines someone would otherwise have to be talked through collecting
/// over a bug report.
QString environmentText() {
    return QStringLiteral("Qt %1 · %2")
        .arg(QString::fromLatin1(qVersion()),
             QSslSocket::supportsSsl() ? QSslSocket::sslLibraryVersionString()
                                       : QCoreApplication::translate("AboutDialog", "no TLS"));
}

}  // namespace

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("About MiracleIRC"));

    auto* icon = new QLabel(this);
    icon->setPixmap(QApplication::windowIcon().pixmap(96, 96));
    icon->setAlignment(Qt::AlignTop);

    auto* name = new QLabel(QStringLiteral("<h2 style='margin:0'>MiracleIRC</h2>"), this);

    auto* version = new QLabel(versionText(), this);
    version->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* environment = new QLabel(environmentText(), this);
    environment->setEnabled(false);

    auto* blurb = new QLabel(
        tr("<p>An mIRC-shaped IRC client for Linux.</p>"
           "<p>A feature clone, not a port. Nothing is decompiled, extracted or copied "
           "from mIRC: the behaviour is reimplemented from the public protocol "
           "specifications and mIRC's published documentation, and the icons are drawn "
           "from scratch.</p>"
           "<p>Licensed under the GNU General Public License, version 3 or later. "
           "This program comes with absolutely no warranty.</p>"),
        this);
    blurb->setWordWrap(true);
    blurb->setMaximumWidth(420);

    auto* text = new QVBoxLayout;
    text->addWidget(name);
    text->addWidget(version);
    text->addWidget(environment);
    text->addSpacing(8);
    text->addWidget(blurb);
    text->addStretch();

    auto* top = new QHBoxLayout;
    top->addWidget(icon);
    top->addSpacing(16);
    top->addLayout(text);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    // Version strings get retyped wrongly into bug reports; this is cheaper
    // than asking someone to read a hash back over a channel.
    QPushButton* copy = buttons->addButton(tr("Copy version"), QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, this, [] {
        QGuiApplication::clipboard()->setText(
            QStringLiteral("MiracleIRC %1 · %2").arg(versionText(), environmentText()));
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(buttons);
}

}  // namespace miracle::gui
