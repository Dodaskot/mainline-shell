// SPDX-License-Identifier: MIT
import QtQuick

// Recovery's page backdrop (ui/theme_assets.h): Daylight peach, lavender, blue and mint;
// the dark theme a graphite page with a faint warm light. Painted from color for any size.
Canvas {
    id: backdrop
    property bool dark: false

    function glow(ctx, x, y, radius, red, green, blue, strength) {
        const light = ctx.createRadialGradient(x, y, 0, x, y, radius)
        light.addColorStop(0, Qt.rgba(red, green, blue, strength))
        light.addColorStop(1, Qt.rgba(red, green, blue, 0))
        ctx.fillStyle = light
        ctx.fillRect(0, 0, width, height)
    }

    onDarkChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        if (width < 1 || height < 1)
            return
        const reach = Math.max(width, height)
        if (dark) {
            const page = ctx.createLinearGradient(0, 0, 0, height)
            page.addColorStop(0, "#191c22")
            page.addColorStop(1, "#0b0d10")
            ctx.fillStyle = page
            ctx.fillRect(0, 0, width, height)
            glow(ctx, width * 0.5, height * 0.18, reach * 0.55, 1, 0.60, 0.29, 0.10)
            glow(ctx, 0, height, reach * 0.6, 0.29, 0.35, 0.55, 0.12)
            return
        }
        const page = ctx.createLinearGradient(0, 0, 0, height)
        page.addColorStop(0, "#f5effb")
        page.addColorStop(0.55, "#dfe2f8")
        page.addColorStop(1, "#dcecf1")
        ctx.fillStyle = page
        ctx.fillRect(0, 0, width, height)
        glow(ctx, width, 0, reach * 0.62, 0.98, 0.83, 0.78, 0.95)
        glow(ctx, 0, height * 0.42, reach * 0.55, 0.84, 0.77, 0.98, 0.92)
        glow(ctx, width, height * 0.72, reach * 0.55, 0.73, 0.83, 0.97, 0.90)
        glow(ctx, 0, height, reach * 0.5, 0.78, 0.93, 0.86, 0.95)
    }
}
