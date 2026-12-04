// SPDX-License-Identifier: MIT
import QtQuick

Canvas {
    id: icon
    property string glyph
    property color ink: "#4a41e4"
    implicitWidth: 22
    implicitHeight: 22
    onGlyphChanged: requestPaint()
    onInkChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        ctx.clearRect(0, 0, width, height)
        ctx.scale(width / 24, height / 24)
        ctx.strokeStyle = ink
        ctx.lineWidth = 1.65
        ctx.lineJoin = "round"
        ctx.lineCap = "round"
        ctx.beginPath()
        switch (glyph) {
        case "account":
            ctx.arc(12, 6.7, 4, 0, Math.PI * 2)
            ctx.moveTo(4, 21)
            ctx.lineTo(4, 20)
            ctx.bezierCurveTo(4, 9.7, 20, 9.7, 20, 20)
            ctx.lineTo(20, 21)
            ctx.closePath()
            break
        case "lock":
            ctx.moveTo(7, 11)
            ctx.lineTo(7, 7.5)
            ctx.arc(12, 7.5, 5, Math.PI, 0)
            ctx.lineTo(17, 11)
            ctx.rect(4.5, 11, 15, 10)
            break
        case "eye":
        case "eyeHidden":
            ctx.moveTo(2, 12)
            ctx.quadraticCurveTo(12, -0.5, 22, 12)
            ctx.quadraticCurveTo(12, 24.5, 2, 12)
            ctx.moveTo(15, 12)
            ctx.arc(12, 12, 3, 0, Math.PI * 2)
            if (glyph === "eyeHidden") {
                ctx.moveTo(4, 20)
                ctx.lineTo(20, 4)
            }
            break
        case "keyboard":
            ctx.rect(2.5, 5, 19, 14)
            for (let row = 0; row < 2; ++row) {
                for (let key = 0; key < 4; ++key) {
                    ctx.moveTo(6.5 + key * 3.7, 9.3 + row * 3.2)
                    ctx.lineTo(7.5 + key * 3.7, 9.3 + row * 3.2)
                }
            }
            ctx.moveTo(8, 16)
            ctx.lineTo(16, 16)
            break
        case "session":
            ctx.rect(3, 5, 18, 14)
            ctx.moveTo(6, 9)
            ctx.lineTo(9, 12)
            ctx.lineTo(6, 15)
            ctx.moveTo(12, 15)
            ctx.lineTo(17, 15)
            break
        case "power":
            ctx.moveTo(12, 3)
            ctx.lineTo(12, 12)
            ctx.moveTo(17.5, 6)
            ctx.arc(12, 13, 8.9, -0.9, Math.PI * 1.29)
            break
        case "chevron":
            ctx.moveTo(6, 9)
            ctx.lineTo(12, 15)
            ctx.lineTo(18, 9)
            break
        case "up":
            ctx.moveTo(5, 15)
            ctx.lineTo(12, 8)
            ctx.lineTo(19, 15)
            break
        case "back":
            ctx.moveTo(15, 5)
            ctx.lineTo(8, 12)
            ctx.lineTo(15, 19)
            break
        case "erase":
            ctx.moveTo(8, 5)
            ctx.lineTo(21, 5)
            ctx.lineTo(21, 19)
            ctx.lineTo(8, 19)
            ctx.lineTo(2, 12)
            ctx.closePath()
            ctx.moveTo(11, 9)
            ctx.lineTo(17, 15)
            ctx.moveTo(17, 9)
            ctx.lineTo(11, 15)
            break
        case "restart":
            ctx.arc(12, 12, 8, -Math.PI * 0.35, Math.PI * 1.45)
            ctx.moveTo(16.5, 2.5)
            ctx.lineTo(18.5, 5.4)
            ctx.lineTo(15.2, 6.6)
            break
        case "suspend":
            ctx.moveTo(15.5, 3.5)
            ctx.arc(12, 12, 8.6, -1.17, 2.74, true)
            ctx.bezierCurveTo(9.5, 15, 16, 9, 15.5, 3.5)
            break
        }
        ctx.stroke()
    }
}
