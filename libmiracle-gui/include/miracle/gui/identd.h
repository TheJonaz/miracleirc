// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringList>

namespace miracle::gui {

/// What the machine can currently answer when an IRC server asks who is at
/// the other end of the connection.
///
/// Ident (RFC 1413) is answered by a daemon on port 113, not by us: binding
/// a port below 1024 needs privileges a chat client has no business holding,
/// which is why mIRC's built-in identd has no straight equivalent on Linux.
/// So this reports on the system's daemon and offers to turn it on, rather
/// than pretending to be one.
struct IdentdStatus {
    bool installed = false;   ///< A daemon binary is on the system.
    QString program;          ///< Its path, when there is one.
    QString version;          ///< As the daemon reports it, when it will.
    QString unit;             ///< The systemd unit that runs it, if any.
    bool unitKnown = false;
    bool unitEnabled = false;
    bool unitActive = false;
    bool listening = false;   ///< Something is bound to port 113 right now.
    QString identUser;        ///< The name a server will most likely be told.

    /// True when a server asking port 113 will get an answer.
    [[nodiscard]] bool answering() const { return listening; }
};

/// Inspects the system. Cheap enough to call when the dialog opens and when
/// the user asks for a refresh; it runs systemctl and reads /proc, and does
/// not touch the network.
[[nodiscard]] IdentdStatus probeIdentd();

/// The command that would install a daemon, for the user to see before it
/// runs — and to run themselves if they would rather not be asked for a
/// password by a chat client.
[[nodiscard]] QStringList identdInstallCommand();

/// The command that turns the installed daemon on at boot and now.
[[nodiscard]] QStringList identdEnableCommand(const IdentdStatus& status);
[[nodiscard]] QStringList identdDisableCommand(const IdentdStatus& status);

}  // namespace miracle::gui
