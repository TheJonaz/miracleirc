// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QPixmap>
#include <QRect>
#include <QWidget>

class QScreen;

namespace miracle::gui {

/// Grabs the whole desktop — every screen, as one picture.
///
/// X11 gives this for free: the root window already spans the virtual
/// desktop, so one grab covers a three-monitor setup without stitching.
/// Returns a null pixmap when the platform will not allow it, which is what
/// Wayland does unless a portal is involved.
[[nodiscard]] QPixmap grabDesktop();

/// The rectangle that whole picture covers, in the coordinates the window
/// system uses — so a selection made on it can be read back as a screen
/// position.
[[nodiscard]] QRect desktopBounds();

/// A full-screen sheet showing the frozen desktop, dimmed, on which a
/// rectangle is dragged out.
///
/// Freezing first is what makes the choice honest: the picture the user is
/// selecting from is exactly the one that will be uploaded, including this
/// client's own windows and any menu that happened to be open. Escape, or a
/// right-click, gives up.
class ScreenshotOverlay : public QWidget {
    Q_OBJECT

public:
    /// Runs the selection and returns what was picked. A null pixmap means
    /// the user gave up, or there was nothing to grab.
    [[nodiscard]] static QPixmap pick(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    explicit ScreenshotOverlay(QPixmap frozen, QRect bounds, QWidget* parent);

    [[nodiscard]] QRect selection() const;

    QPixmap frozen_;
    QRect bounds_;
    QPoint origin_;
    QPoint corner_;
    bool dragging_ = false;
    QPixmap picked_;
};

}  // namespace miracle::gui
