// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/identd.h"

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace miracle::gui {
namespace {

/// Ident lives on 113; /proc writes ports in hex.
constexpr int kIdentPort = 113;
constexpr char kListenState[] = "0A";

/// In preference order. oidentd is what Debian and Fedora both ship and the
/// only one of these that is still maintained, so it is what we offer to
/// install; the others are recognised because a machine that has one does
/// not need a second.
const char* const kDaemons[] = {"oidentd", "ident2", "nullidentd", "identd", "in.identd"};

/// Daemons live in sbin, which is not on a desktop session's PATH.
const char* const kExtraPaths[] = {"/usr/sbin", "/sbin", "/usr/local/sbin"};

QString findDaemon(QString* nameOut) {
    QStringList paths = QString::fromLocal8Bit(qgetenv("PATH")).split(QLatin1Char(':'),
                                                                     Qt::SkipEmptyParts);
    for (const char* extra : kExtraPaths) {
        paths.append(QString::fromLatin1(extra));
    }
    for (const char* daemon : kDaemons) {
        const QString name = QString::fromLatin1(daemon);
        const QString found = QStandardPaths::findExecutable(name, paths);
        if (!found.isEmpty()) {
            *nameOut = name;
            return found;
        }
    }
    return QString();
}

/// Runs a short command and returns its output, or an empty string if it is
/// not there or takes longer than a dialog should wait for.
QString run(const QString& program, const QStringList& arguments, int timeoutMs = 2000) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, arguments);
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(200);
        return QString();
    }
    return QString::fromLocal8Bit(process.readAll()).trimmed();
}

/// True when anything holds port 113 open. Read from /proc rather than by
/// trying to bind, because binding would either fail for lack of privilege
/// or briefly take the port away from the daemon we are asking about.
bool listeningOn113() {
    for (const char* path : {"/proc/net/tcp", "/proc/net/tcp6"}) {
        QFile file(QString::fromLatin1(path));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        // sl  local_address rem_address st ...
        file.readLine();  // header
        while (!file.atEnd()) {
            const QStringList fields = QString::fromLatin1(file.readLine())
                                           .simplified()
                                           .split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (fields.size() < 4) {
                continue;
            }
            const int colon = fields.at(1).lastIndexOf(QLatin1Char(':'));
            if (colon < 0) {
                continue;
            }
            bool ok = false;
            const int port = fields.at(1).mid(colon + 1).toInt(&ok, 16);
            if (ok && port == kIdentPort && fields.at(3) == QLatin1String(kListenState)) {
                return true;
            }
        }
    }
    // No /proc/net on the BSDs; sockstat says the same, one line per socket
    // under a header.
    const QString sockstat = QStandardPaths::findExecutable(
        QStringLiteral("sockstat"), {QStringLiteral("/usr/bin")});
    if (!sockstat.isEmpty()) {
        const QString listening = run(sockstat, {QStringLiteral("-l"), QStringLiteral("-P"),
                                                 QStringLiteral("tcp"), QStringLiteral("-p"),
                                                 QString::number(kIdentPort)});
        return listening.count(QLatin1Char('\n')) >= 1;
    }
    return false;
}

QString unitFor(const QString& daemon) {
    const QString systemctl = QStandardPaths::findExecutable(QStringLiteral("systemctl"));
    if (systemctl.isEmpty()) {
        return QString();
    }
    // A socket-activated unit is the better answer when both exist: the
    // daemon then starts only when a server actually asks.
    for (const QString& candidate : {daemon + QStringLiteral(".socket"),
                                     daemon + QStringLiteral(".service")}) {
        const QString state = run(systemctl, {QStringLiteral("list-unit-files"),
                                              QStringLiteral("--no-legend"), candidate});
        if (!state.isEmpty()) {
            return candidate;
        }
    }
    return QString();
}

}  // namespace

IdentdStatus probeIdentd() {
    IdentdStatus status;
    status.identUser = QString::fromLocal8Bit(qgetenv("USER"));
    if (status.identUser.isEmpty()) {
        status.identUser = QStandardPaths::displayName(QStandardPaths::HomeLocation);
    }

    QString name;
    status.program = findDaemon(&name);
    status.installed = !status.program.isEmpty();
    status.listening = listeningOn113();

    if (!status.installed) {
        return status;
    }

    // oidentd prints its version to stderr and exits non-zero on some
    // builds, which is why the channels are merged and the code ignored.
    const QString reported = run(status.program, {QStringLiteral("--version")});
    if (!reported.isEmpty()) {
        status.version = reported.section(QLatin1Char('\n'), 0, 0).trimmed();
    }

    status.unit = unitFor(name);
    status.unitKnown = !status.unit.isEmpty();
    if (status.unitKnown) {
        const QString systemctl = QStandardPaths::findExecutable(QStringLiteral("systemctl"));
        status.unitEnabled =
            run(systemctl, {QStringLiteral("is-enabled"), status.unit}) == QLatin1String("enabled");
        status.unitActive =
            run(systemctl, {QStringLiteral("is-active"), status.unit}) == QLatin1String("active");
    }
    return status;
}

QStringList identdInstallCommand() {
    // Only the package manager that is actually here. Offering apt on a
    // machine without it would be a button that cannot work.
    if (!QStandardPaths::findExecutable(QStringLiteral("apt-get")).isEmpty()) {
        return {QStringLiteral("pkexec"), QStringLiteral("apt-get"), QStringLiteral("install"),
                QStringLiteral("-y"), QStringLiteral("oidentd")};
    }
    if (!QStandardPaths::findExecutable(QStringLiteral("dnf")).isEmpty()) {
        return {QStringLiteral("pkexec"), QStringLiteral("dnf"), QStringLiteral("install"),
                QStringLiteral("-y"), QStringLiteral("oidentd")};
    }
    if (!QStandardPaths::findExecutable(QStringLiteral("pkg"),
                                        {QStringLiteral("/usr/sbin")}).isEmpty()) {
        return {QStringLiteral("pkexec"), QStringLiteral("pkg"), QStringLiteral("install"),
                QStringLiteral("-y"), QStringLiteral("oidentd")};
    }
    if (!QStandardPaths::findExecutable(QStringLiteral("pacman")).isEmpty()) {
        return {QStringLiteral("pkexec"), QStringLiteral("pacman"), QStringLiteral("-S"),
                QStringLiteral("--noconfirm"), QStringLiteral("oidentd")};
    }
    return {};
}

QStringList identdEnableCommand(const IdentdStatus& status) {
    if (!status.unitKnown) {
        return {};
    }
    return {QStringLiteral("pkexec"), QStringLiteral("systemctl"), QStringLiteral("enable"),
            QStringLiteral("--now"), status.unit};
}

QStringList identdDisableCommand(const IdentdStatus& status) {
    if (!status.unitKnown) {
        return {};
    }
    return {QStringLiteral("pkexec"), QStringLiteral("systemctl"), QStringLiteral("disable"),
            QStringLiteral("--now"), status.unit};
}

}  // namespace miracle::gui
