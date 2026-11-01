// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// The few toolbar symbols the app needs, drawn rather than taken from a font:
// a phone's system font has no ☰ or ➤, and shows a box instead.
Canvas {
    id: icon
    property string name
    property color color: "#ffffff"

    implicitWidth: 24
    implicitHeight: 24

    onNameChanged: requestPaint()
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()

    onPaint: {
        const c = getContext("2d")
        c.reset()
        // Drawn on a 24-unit grid, scaled to whatever size the icon is given.
        const s = Math.min(width, height, 24) / 24
        c.translate((width - 24 * s) / 2, (height - 24 * s) / 2)
        c.scale(s, s)
        c.strokeStyle = icon.color
        c.fillStyle = icon.color
        c.lineWidth = 2
        c.lineCap = "round"
        c.lineJoin = "round"

        c.beginPath()
        switch (icon.name) {
        case "menu":
            for (const y of [6, 12, 18]) {
                c.moveTo(4, y)
                c.lineTo(20, y)
            }
            c.stroke()
            break
        case "back":
            c.moveTo(15, 5)
            c.lineTo(8, 12)
            c.lineTo(15, 19)
            c.stroke()
            break
        case "more":
            for (const y of [5, 12, 19]) {
                c.moveTo(14, y)
                c.arc(12, y, 2, 0, 2 * Math.PI)
            }
            c.fill()
            break
        case "send":
            c.moveTo(3, 20)
            c.lineTo(21, 12)
            c.lineTo(3, 4)
            c.lineTo(6, 12)
            c.closePath()
            c.fill()
            break
        case "complete":
            c.moveTo(3, 12)
            c.lineTo(16, 12)
            c.moveTo(11, 7)
            c.lineTo(16, 12)
            c.lineTo(11, 17)
            c.moveTo(20, 5)
            c.lineTo(20, 19)
            c.stroke()
            break
        case "down":
            c.moveTo(12, 4)
            c.lineTo(12, 19)
            c.moveTo(6, 13)
            c.lineTo(12, 19)
            c.lineTo(18, 13)
            c.stroke()
            break
        case "plus":
            c.moveTo(12, 5)
            c.lineTo(12, 19)
            c.moveTo(5, 12)
            c.lineTo(19, 12)
            c.stroke()
            break
        }
    }
}
