// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Item {
    id: status
    height: 40

    required property date now
    required property bool showClock
    required property bool ukrainianLabels
    property bool showIdentity: true
    property var hardware: ({})
    readonly property color foreground: "#f4f5f7"
    readonly property color accent: "#fca65c"

    Row {
        anchors { left: parent.left; leftMargin: 16; verticalCenter: parent.verticalCenter }
        spacing: 8

        Canvas {
            width: 20
            height: 20
            visible: status.showIdentity
            anchors.verticalCenter: parent.verticalCenter
            onPaint: {
                const pen = getContext("2d")
                pen.clearRect(0, 0, width, height)
                pen.strokeStyle = status.accent
                pen.lineWidth = 1.5
                pen.lineCap = "round"
                pen.lineJoin = "round"
                pen.beginPath()
                pen.moveTo(10, 3)
                pen.lineTo(18, 7)
                pen.lineTo(10, 11)
                pen.lineTo(2, 7)
                pen.closePath()
                pen.moveTo(2, 11)
                pen.lineTo(10, 15)
                pen.lineTo(18, 11)
                pen.moveTo(2, 15)
                pen.lineTo(10, 19)
                pen.lineTo(18, 15)
                pen.stroke()
            }
        }

        Label {
            anchors.verticalCenter: parent.verticalCenter
            visible: status.showClock
            text: Qt.formatTime(status.now, "HH:mm")
            color: status.foreground
            font.pixelSize: 15
        }
    }

    Row {
        anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
        spacing: 8

        Rectangle {
            id: bluetooth
            objectName: "bluetoothStatus"
            readonly property string stateName: status.hardware.bluetooth || ""
            readonly property bool connected: stateName === "connected"
            width: connected ? 28 : 18
            height: 20
            radius: height / 2
            visible: stateName === "off" || stateName === "on" || connected
            color: connected ? status.accent : "transparent"
            anchors.verticalCenter: parent.verticalCenter
            Accessible.role: Accessible.StaticText
            Accessible.name: {
                if (connected)
                    return status.ukrainianLabels ? "Bluetooth підключено" : qsTr("Bluetooth connected")
                if (stateName === "on")
                    return status.ukrainianLabels ? "Bluetooth увімкнено" : qsTr("Bluetooth on")
                return status.ukrainianLabels ? "Bluetooth вимкнено" : qsTr("Bluetooth off")
            }

            Canvas {
                id: bluetoothGlyph
                width: 16
                height: 18
                anchors.centerIn: parent
                Connections {
                    target: bluetooth
                    function onStateNameChanged() { bluetoothGlyph.requestPaint() }
                }
                onPaint: {
                    const pen = getContext("2d")
                    pen.clearRect(0, 0, width, height)
                    pen.strokeStyle = bluetooth.connected ? "#231407" :
                                      bluetooth.stateName === "off" ? "#aeb7c5" : status.foreground
                    pen.lineWidth = 1.4
                    pen.lineCap = "round"
                    pen.lineJoin = "round"
                    pen.beginPath()
                    pen.moveTo(3, 5)
                    pen.lineTo(12, 12.5)
                    pen.lineTo(8, 16)
                    pen.lineTo(8, 2)
                    pen.lineTo(12, 5.5)
                    pen.lineTo(3, 13)
                    if (bluetooth.stateName === "off") {
                        pen.moveTo(2, 2)
                        pen.lineTo(14, 16)
                    }
                    pen.stroke()
                }
            }
        }

        Canvas {
            id: wifi
            objectName: "wifiStatus"
            readonly property int strength: status.hardware.wifiStrength ?? -1
            width: 20
            height: 20
            anchors.verticalCenter: parent.verticalCenter
            visible: status.hardware.wifiConnected === true
            Accessible.role: Accessible.StaticText
            Accessible.name: strength >= 0
                             ? (status.ukrainianLabels ? "Сигнал Wi-Fi %1%" : qsTr("Wi-Fi signal %1%")).arg(strength)
                             : (status.ukrainianLabels ? "Wi-Fi підключено" : qsTr("Wi-Fi connected"))
            onStrengthChanged: requestPaint()
            onPaint: {
                const pen = getContext("2d")
                pen.clearRect(0, 0, width, height)
                pen.lineWidth = 1.5
                pen.lineCap = "round"
                for (let level = 1; level <= 3; level++) {
                    pen.strokeStyle = strength < 0 ? "#aeb7c5"
                                    : strength > (level - 1) * 33 ? status.foreground : "#667183"
                    pen.beginPath()
                    pen.arc(10, 16, level * 4, -2.35, -0.79)
                    pen.stroke()
                }
                pen.fillStyle = status.foreground
                pen.beginPath()
                pen.arc(10, 16, 1.35, 0, 2 * Math.PI)
                pen.fill()
            }
        }

        Row {
            id: battery
            objectName: "batteryStatus"
            readonly property int percent: status.hardware.batteryPercent ?? -1
            readonly property bool charging: status.hardware.batteryCharging === true
            readonly property color ink: charging ? "#a8e3b2" : percent < 20 ? "#ffac9e" : status.foreground
            visible: percent >= 0
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            Accessible.role: Accessible.StaticText
            Accessible.name: charging
                             ? (status.ukrainianLabels ? "Батарея заряджається, %1%" : qsTr("Battery charging, %1%")).arg(percent)
                             : (status.ukrainianLabels ? "Батарея %1%" : qsTr("Battery %1%")).arg(percent)

            Canvas {
                id: batteryGlyph
                width: 24
                height: 16
                anchors.verticalCenter: parent.verticalCenter
                Connections {
                    target: battery
                    function onPercentChanged() { batteryGlyph.requestPaint() }
                    function onInkChanged() { batteryGlyph.requestPaint() }
                }
                onPaint: {
                    const pen = getContext("2d")
                    pen.clearRect(0, 0, width, height)
                    pen.strokeStyle = battery.ink
                    pen.fillStyle = battery.ink
                    pen.lineWidth = 1
                    pen.beginPath()
                    pen.roundedRect(1, 2.5, 19, 11, 3, 3)
                    pen.stroke()
                    pen.fillRect(21, 6, 2, 4)
                    pen.fillRect(3, 4.5, 15 * battery.percent / 100, 7)
                    if (battery.charging) {
                        pen.fillStyle = status.foreground
                        pen.strokeStyle = "#18222b"
                        pen.beginPath()
                        pen.moveTo(11, 3.5)
                        pen.lineTo(7.5, 8.5)
                        pen.lineTo(10.5, 8.5)
                        pen.lineTo(9.5, 12.5)
                        pen.lineTo(13.5, 7.5)
                        pen.lineTo(10.5, 7.5)
                        pen.closePath()
                        pen.stroke()
                        pen.fill()
                    }
                }
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                Accessible.ignored: true
                text: battery.percent + "%"
                color: battery.ink
                font.pixelSize: 14
            }
        }
    }
}
