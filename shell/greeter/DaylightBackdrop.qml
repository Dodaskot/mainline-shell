// SPDX-License-Identifier: MIT
import QtQuick

Canvas {
    id: backdrop

    function softRim(ctx, red, green, blue) {
        ctx.strokeStyle = Qt.rgba(red, green, blue, 0.045)
        ctx.lineWidth = 22
        ctx.stroke()
        ctx.strokeStyle = Qt.rgba(red, green, blue, 0.065)
        ctx.lineWidth = 14
        ctx.stroke()
        ctx.strokeStyle = Qt.rgba(red, green, blue, 0.095)
        ctx.lineWidth = 8
        ctx.stroke()
        ctx.strokeStyle = Qt.rgba(red, green, blue, 0.23)
        ctx.lineWidth = 3.5
        ctx.stroke()
    }

    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        ctx.clearRect(0, 0, width, height)
        if (width < 1 || height < 1)
            return
        const scale = Math.max(width / 1000, height / 600)
        ctx.translate((width - 1000 * scale) / 2, (height - 600 * scale) / 2)
        ctx.scale(scale, scale)

        const sky = ctx.createLinearGradient(0, 0, 1000, 600)
        sky.addColorStop(0, "#10264e")
        sky.addColorStop(0.54, "#225184")
        sky.addColorStop(1, "#273967")
        ctx.fillStyle = sky
        ctx.fillRect(0, 0, 1000, 600)

        const leftFold = ctx.createLinearGradient(30, 600, 540, 40)
        leftFold.addColorStop(0, "#3d93bd")
        leftFold.addColorStop(0.24, "#464d96")
        leftFold.addColorStop(0.49, "#9d8bb7")
        leftFold.addColorStop(0.76, "#3a3f7b")
        leftFold.addColorStop(1, "#182e54")
        ctx.beginPath()
        ctx.moveTo(-50, 550)
        ctx.bezierCurveTo(44, 335, 176, 218, 234, 117)
        ctx.bezierCurveTo(304, 10, 493, 63, 512, 213)
        ctx.bezierCurveTo(523, 361, 459, 514, 387, 650)
        ctx.lineTo(-50, 650)
        ctx.closePath()
        ctx.fillStyle = leftFold
        ctx.fill()
        softRim(ctx, 0.77, 0.76, 1)

        const upperFold = ctx.createLinearGradient(352, 275, 844, 32)
        upperFold.addColorStop(0, "#6980bb")
        upperFold.addColorStop(0.30, "#adbbe7")
        upperFold.addColorStop(0.62, "#45557e")
        upperFold.addColorStop(1, "#1a4565")
        ctx.beginPath()
        ctx.moveTo(303, 611)
        ctx.bezierCurveTo(367, 379, 374, 202, 516, 21)
        ctx.bezierCurveTo(597, -84, 747, -67, 821, 13)
        ctx.bezierCurveTo(657, 235, 599, 466, 556, 631)
        ctx.closePath()
        ctx.fillStyle = upperFold
        ctx.fill()
        softRim(ctx, 0.88, 0.93, 1)

        const blueFold = ctx.createLinearGradient(621, 532, 963, 78)
        blueFold.addColorStop(0, "#343a6b")
        blueFold.addColorStop(0.27, "#4994bb")
        blueFold.addColorStop(0.49, "#72bdce")
        blueFold.addColorStop(0.69, "#356887")
        blueFold.addColorStop(1, "#183753")
        ctx.beginPath()
        ctx.moveTo(485, 640)
        ctx.bezierCurveTo(518, 463, 613, 276, 816, 66)
        ctx.bezierCurveTo(893, -14, 976, -23, 1060, -16)
        ctx.lineTo(1060, 192)
        ctx.bezierCurveTo(879, 265, 709, 383, 691, 633)
        ctx.closePath()
        ctx.fillStyle = blueFold
        ctx.fill()
        softRim(ctx, 0.89, 0.95, 1)

        const foreground = ctx.createLinearGradient(0, 600, 570, 355)
        foreground.addColorStop(0, "#56b5d8")
        foreground.addColorStop(0.43, "#577ec1")
        foreground.addColorStop(0.73, "#575188")
        foreground.addColorStop(1, "#273659")
        ctx.beginPath()
        ctx.moveTo(-32, 490)
        ctx.bezierCurveTo(49, 369, 206, 347, 306, 404)
        ctx.bezierCurveTo(367, 441, 412, 565, 615, 640)
        ctx.lineTo(-32, 640)
        ctx.closePath()
        ctx.fillStyle = foreground
        ctx.fill()
        softRim(ctx, 0.58, 0.93, 1)

        const light = ctx.createRadialGradient(530, 63, 4, 530, 63, 216)
        light.addColorStop(0, Qt.rgba(0.94, 0.94, 1, 0.64))
        light.addColorStop(0.45, Qt.rgba(0.91, 0.92, 1, 0.31))
        light.addColorStop(1, Qt.rgba(0.90, 0.94, 1, 0))
        ctx.fillStyle = light
        ctx.fillRect(0, 0, 1000, 600)

        const bounce = ctx.createRadialGradient(252, 501, 6, 252, 501, 294)
        bounce.addColorStop(0, Qt.rgba(0.51, 0.56, 1, 0.31))
        bounce.addColorStop(0.45, Qt.rgba(0.42, 0.69, 1, 0.17))
        bounce.addColorStop(1, Qt.rgba(0.48, 0.69, 1, 0))
        ctx.fillStyle = bounce
        ctx.fillRect(0, 0, 1000, 600)
    }
}
