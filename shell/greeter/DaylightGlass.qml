// SPDX-License-Identifier: MIT
import QtQuick

Item {
    id: glass
    property real radius: 12
    property color topTint: "#e3eee8fc"
    property color bottomTint: "#dbc9dff3"
    property color focusBorder: "transparent"
    property bool contactShadow: true
    property bool deepRim: false

    Canvas {
        id: paint
        x: -8
        y: -8
        width: glass.width + 16
        height: glass.height + 16

        function roundPath(ctx, x, y, width, height, radius) {
            const r = Math.min(radius, width / 2, height / 2)
            ctx.beginPath()
            ctx.moveTo(x + r, y)
            ctx.arcTo(x + width, y, x + width, y + height, r)
            ctx.arcTo(x + width, y + height, x, y + height, r)
            ctx.arcTo(x, y + height, x, y, r)
            ctx.arcTo(x, y, x + width, y, r)
            ctx.closePath()
        }

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            const w = glass.width
            const h = glass.height
            ctx.reset()
            ctx.clearRect(0, 0, width, height)
            if (w < 4 || h < 4)
                return

            if (glass.contactShadow) {
                for (let spread = 7; spread >= 1; --spread) {
                    roundPath(ctx, 8 - spread, 11 - spread, w + spread * 2,
                              h + spread * 2, glass.radius + spread)
                    ctx.fillStyle = Qt.rgba(0.10, 0.13, 0.31, 0.009 * (8 - spread))
                    ctx.fill()
                }
            }

            const body = ctx.createLinearGradient(10, 8, w + 4, h + 8)
            body.addColorStop(0, glass.topTint)
            body.addColorStop(1, glass.bottomTint)
            roundPath(ctx, 8, 8, w, h, glass.radius)
            ctx.fillStyle = body
            ctx.fill()

            if (glass.deepRim) {
                ctx.save()
                ctx.clip()
                const tint = ctx.createRadialGradient(12, 12, 3, 12, 12, Math.max(w, h) * 0.70)
                tint.addColorStop(0, Qt.rgba(0.74, 0.48, 1, 0.40))
                tint.addColorStop(0.48, Qt.rgba(0.84, 0.70, 1, 0.18))
                tint.addColorStop(1, Qt.rgba(0.84, 0.70, 1, 0))
                ctx.fillStyle = tint
                ctx.fillRect(8, 8, w, h)

                const cool = ctx.createRadialGradient(w + 8, h + 8, 3, w + 8, h + 8, Math.max(w, h) * 0.62)
                cool.addColorStop(0, Qt.rgba(0.70, 1, 0.86, 0.50))
                cool.addColorStop(0.48, Qt.rgba(0.70, 0.98, 1, 0.23))
                cool.addColorStop(1, Qt.rgba(0.70, 0.98, 1, 0))
                ctx.fillStyle = cool
                ctx.fillRect(8, 8, w, h)
                ctx.restore()
            }

            const rim = ctx.createLinearGradient(12, 8, w, h + 6)
            rim.addColorStop(0, Qt.rgba(0.78, 0.72, 1, 0.86))
            rim.addColorStop(0.24, Qt.rgba(1, 1, 1, 0.99))
            rim.addColorStop(0.53, Qt.rgba(0.80, 0.85, 1, 0.72))
            rim.addColorStop(0.78, Qt.rgba(0.85, 0.98, 1, 0.95))
            rim.addColorStop(1, Qt.rgba(1, 0.99, 0.74, 0.89))
            roundPath(ctx, 9.5, 9.5, w - 3, h - 3, glass.radius - 1.5)
            ctx.strokeStyle = rim
            ctx.lineWidth = glass.deepRim ? 3 : 2
            ctx.stroke()

            const inner = ctx.createLinearGradient(8, 10, 16, h + 6)
            inner.addColorStop(0, Qt.rgba(1, 1, 1, 0.71))
            inner.addColorStop(0.39, Qt.rgba(0.46, 0.47, 0.68, 0.21))
            inner.addColorStop(0.84, Qt.rgba(0.46, 0.47, 0.68, 0.25))
            inner.addColorStop(1, Qt.rgba(0.87, 0.96, 1, 0.78))
            roundPath(ctx, 11.5, 11.5, w - 7, h - 7, Math.max(1, glass.radius - 3.5))
            ctx.strokeStyle = inner
            ctx.lineWidth = 1
            ctx.stroke()

            if (glass.focusBorder.a > 0) {
                roundPath(ctx, 9, 9, w - 2, h - 2, glass.radius - 1)
                ctx.strokeStyle = glass.focusBorder
                ctx.lineWidth = 2
                ctx.stroke()
            }
        }
    }

    onTopTintChanged: paint.requestPaint()
    onBottomTintChanged: paint.requestPaint()
    onRadiusChanged: paint.requestPaint()
    onFocusBorderChanged: paint.requestPaint()
    onContactShadowChanged: paint.requestPaint()
    onDeepRimChanged: paint.requestPaint()
}
