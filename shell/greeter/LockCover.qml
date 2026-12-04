// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Recovery's lock cover (ui/recovery_ui.c render_lockscreen): the lock, the time on a soft
// blurred tint, the date, and a swipe up to the password page.
Item {
    id: cover

    required property date now
    required property bool ukrainianLabels
    property Tones tones: Tones { }
    signal signInRequested()

    function focusAction() {
        openButton.forceActiveFocus()
    }

    DragHandler {
        id: swipe
        target: null
        xAxis.enabled: false
        onActiveTranslationChanged: {
            if (active && activeTranslation.y <= -56)
                cover.signInRequested()
        }
    }

    Column {
        id: clockGroup
        width: Math.max(0, cover.width - 32)
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.max(8, (cover.height - height - openButton.height) * (cover.height > cover.width ? 0.16 : 0.3))
           + Math.max(-28, Math.min(0, swipe.activeTranslation.y / 2))
        spacing: cover.height < 440 ? 2 : 10

        SignInIcon {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 30
            height: 30
            glyph: "lock"
            ink: cover.tones.ink
        }

        Item {
            id: clockCard
            width: Math.min(parent.width, 460)
            height: clock.implicitHeight + (cover.height < 440 ? 16 : 44)
            anchors.horizontalCenter: parent.horizontalCenter
            Canvas {
                id: tint
                anchors.fill: parent
                anchors.margins: -12
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                Connections {
                    target: cover.tones
                    function onTintChanged() { tint.requestPaint() }
                }
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.reset()
                    const c = cover.tones.tint
                    const strength = cover.tones.dark ? 0.24 : 0.55
                    ctx.save()
                    ctx.translate(width / 2, height / 2)
                    ctx.scale(width / 2, height / 2)
                    const blob = ctx.createRadialGradient(0, 0, 0, 0, 0, 1)
                    blob.addColorStop(0, Qt.rgba(c.r, c.g, c.b, strength))
                    blob.addColorStop(0.6, Qt.rgba(c.r, c.g, c.b, strength * 0.8))
                    blob.addColorStop(1, Qt.rgba(c.r, c.g, c.b, 0))
                    ctx.fillStyle = blob
                    ctx.fillRect(-1, -1, 2, 2)
                    ctx.restore()
                }
            }
            Label {
                id: clock
                objectName: "lockClock"
                anchors.centerIn: parent
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Qt.formatTime(cover.now, "HH:mm")
                color: cover.tones.ink
                font.weight: Font.Light
                font.pixelSize: Math.floor(Math.max(28, Math.min(cover.width * 0.25, cover.height * 0.2, 120)))
            }
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: cover.now.toLocaleDateString(Qt.locale(), Locale.LongFormat)
            color: cover.tones.ink
            font.pixelSize: cover.height < 440 ? 15 : 17
            wrapMode: Text.Wrap
        }
    }

    AbstractButton {
        id: openButton
        objectName: "openSignIn"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.min(40, parent.height * 0.05)
        width: Math.min(320, parent.width - 32)
        height: 72
        text: cover.ukrainianLabels ? "Проведіть вгору, щоб увійти" : qsTr("Swipe up to sign in")
        Accessible.role: Accessible.Button
        Accessible.name: cover.ukrainianLabels ? "Відкрити вхід" : qsTr("Open sign-in")
        Keys.onReturnPressed: cover.signInRequested()
        Keys.onEnterPressed: cover.signInRequested()
        onClicked: cover.signInRequested()
        background: Rectangle {
            radius: 18
            color: openButton.hovered ? Qt.rgba(cover.tones.accent.r, cover.tones.accent.g, cover.tones.accent.b, 0.10)
                                      : "transparent"
            border.width: openButton.visualFocus ? 2 : 0
            border.color: cover.tones.accent
        }
        contentItem: Column {
            spacing: 2
            SignInIcon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 30
                height: 30
                glyph: "up"
                ink: cover.tones.ink
            }
            Text {
                width: openButton.width
                text: openButton.text
                color: cover.tones.ink
                font.pixelSize: 14
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }
        }
    }
}
