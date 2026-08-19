// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QMainWindow>
#include <QString>

#include "mircale/eventbus.h"
#include "mircale/gui/chatwindow.h"
#include "mircale/gui/theme.h"
#include "mircale/session.h"

class QMdiArea;
class QMdiSubWindow;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;

namespace mircale::net {
class Connection;
}

namespace mircale::gui {

/// The application window: menu bar, tool bar, tree of open windows, and the
/// MDI area they live in.
///
/// It subscribes to the event bus like anything else — it holds no privileged
/// path to the session, and every line it displays arrived as an event that a
/// script will be able to intercept first.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(EventBus& bus, Session& session, net::Connection& connection,
               QWidget* parent = nullptr);
    ~MainWindow() override;

    void setTheme(Theme theme);

    /// Opens a window for `channel` and joins it once registered.
    void autoJoin(const QString& channel);

    void connectToServer(const QString& host, std::uint16_t port, bool useTls);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildMenus();
    void buildToolBar();
    void buildTree();
    void buildStatusBar();

    void onEvent(const Event& event);

    [[nodiscard]] ChatWindow* statusWindow();
    [[nodiscard]] ChatWindow* findWindow(const QString& target) const;
    ChatWindow* openWindow(const QString& target, WindowKind kind);
    void closeWindow(const QString& target);
    void activateWindow(ChatWindow* window);
    [[nodiscard]] ChatWindow* activeWindow() const;

    void handleInput(const QString& target, const QString& text);
    void runCommand(const QString& target, const QString& name, const QString& rest);

    /// Appends to `target`'s window, or to the status window when there is no
    /// window for it. Nothing is ever silently dropped.
    void appendTo(const QString& target, LineKind kind, const QString& source,
              const QString& text, const QString& prefixes = QString());
    void appendToAll(const std::vector<std::string>& targets, LineKind kind,
                        const QString& source, const QString& text);

    void refreshUsers(const QString& channel);
    void refreshTree();
    void updateStatusBar();

    /// Folded so that window lookup agrees with the network about which names
    /// are the same name.
    [[nodiscard]] QString key(const QString& target) const;

    EventBus& bus_;
    Session& session_;
    net::Connection& connection_;
    EventBus::Token token_ = 0;

    QMdiArea* mdi_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTreeWidgetItem* networkItem_ = nullptr;
    QLabel* statusNick_ = nullptr;
    QLabel* statusServer_ = nullptr;
    QLabel* statusLag_ = nullptr;

    Theme theme_;
    QHash<QString, ChatWindow*> windows_;
    QHash<QString, QMdiSubWindow*> subWindows_;
    QStringList pendingJoins_;
    bool quitting_ = false;
};

}  // namespace mircale::gui
