// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/screenshot.h"

#include <QApplication>
#include <QEventLoop>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QScreen>

namespace miracle::gui {

QRect desktopBounds() {
    QRect bounds;
    for (const QScreen* screen : QGuiApplication::screens()) {
        bounds = bounds.united(screen->geometry());
    }
    return bounds;
}

QPixmap grabDesktop() {
    // One grab per screen, laid out at each screen's own place. QScreen's
    // grabWindow(0) hands back that screen's contents rather than the whole
    // root window — measured, not assumed — so a three-monitor desktop needs
    // stitching, and the gaps a non-rectangular arrangement leaves stay
    // black because there is no desktop there to show.
    const QRect bounds = desktopBounds();
    if (bounds.isEmpty()) {
        return {};
    }
    QPixmap canvas(bounds.size());
    canvas.fill(Qt::black);
    QPainter painter(&canvas);
    bool grabbedAnything = false;
    for (QScreen* screen : QGuiApplication::screens()) {
        QPixmap shot = screen->grabWindow(0);
        if (shot.isNull()) {
            continue;
        }
        shot.setDevicePixelRatio(1.0);
        // Everything here is in logical coordinates, which is what the
        // overlay's mouse events speak; a high-DPI screen grabs more device
        // pixels than that, so it comes back down to its logical size.
        if (shot.size() != screen->geometry().size()) {
            shot = shot.scaled(screen->geometry().size(), Qt::IgnoreAspectRatio,
                               Qt::SmoothTransformation);
        }
        painter.drawPixmap(screen->geometry().topLeft() - bounds.topLeft(), shot);
        grabbedAnything = true;
    }
    return grabbedAnything ? canvas : QPixmap();
}

ScreenshotOverlay::ScreenshotOverlay(QPixmap frozen, QRect bounds, QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                          Qt::BypassWindowManagerHint),
      frozen_(std::move(frozen)),
      bounds_(bounds) {
    setAttribute(Qt::WA_DeleteOnClose, false);
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
    setGeometry(bounds_);
}

QRect ScreenshotOverlay::selection() const {
    return QRect(origin_, corner_).normalized();
}

void ScreenshotOverlay::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.drawPixmap(0, 0, frozen_);

    // Everything outside the selection is dimmed rather than hidden: the
    // surroundings are what tell you whether you have the right rectangle.
    const QRect picked = selection();
    QPainterPath outside;
    outside.addRect(rect());
    if (picked.isValid() && !picked.isEmpty()) {
        QPainterPath inside;
        inside.addRect(picked);
        outside = outside.subtracted(inside);
    }
    painter.fillPath(outside, QColor(0, 0, 0, 120));

    if (picked.isValid() && !picked.isEmpty()) {
        painter.setPen(QPen(QColor(0x60, 0xBA, 0xF0), 1));
        painter.drawRect(picked.adjusted(0, 0, -1, -1));

        // The size, beside the rectangle — the one number that decides
        // whether to redo the selection.
        const QString label =
            QStringLiteral("%1 x %2").arg(picked.width()).arg(picked.height());
        const QFontMetrics metrics(font());
        const QRect box(picked.left(), std::max(0, picked.top() - metrics.height() - 4),
                        metrics.horizontalAdvance(label) + 10, metrics.height() + 4);
        painter.fillRect(box, QColor(0, 0, 0, 170));
        painter.setPen(QColor(0xF3, 0xF8, 0xFF));
        painter.drawText(box, Qt::AlignCenter, label);
    }
}

void ScreenshotOverlay::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        close();  // any other button gives up, as a right-click does elsewhere
        return;
    }
    origin_ = event->pos();
    corner_ = event->pos();
    dragging_ = true;
    update();
}

void ScreenshotOverlay::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_) {
        corner_ = event->pos();
        update();
    }
}

void ScreenshotOverlay::mouseReleaseEvent(QMouseEvent* event) {
    if (!dragging_ || event->button() != Qt::LeftButton) {
        return;
    }
    dragging_ = false;
    corner_ = event->pos();
    const QRect picked = selection();
    // A click rather than a drag is a miss, not a one-pixel screenshot.
    if (picked.width() > 4 && picked.height() > 4) {
        picked_ = frozen_.copy(picked);
    }
    close();
}

void ScreenshotOverlay::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}

QPixmap ScreenshotOverlay::pick(QWidget* parent) {
    const QPixmap frozen = grabDesktop();
    if (frozen.isNull()) {
        return {};
    }

    ScreenshotOverlay overlay(frozen, desktopBounds(), parent);
    overlay.show();
    overlay.raise();
    overlay.activateWindow();
    overlay.setFocus();

    // A nested loop rather than a signal: the caller wants a picture back,
    // and every path out of the overlay ends in close().
    QEventLoop loop;
    QObject::connect(&overlay, &QObject::destroyed, &loop, &QEventLoop::quit);
    overlay.installEventFilter(&overlay);
    while (overlay.isVisible()) {
        loop.processEvents(QEventLoop::WaitForMoreEvents);
    }
    return overlay.picked_;
}

}  // namespace miracle::gui
