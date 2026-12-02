// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Item {
    id: cover

    required property date now
    required property bool ukrainianLabels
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
        y: Math.max(8, (cover.height - height - openButton.height) * 0.26)
           + Math.max(-28, Math.min(0, swipe.activeTranslation.y / 2))
        spacing: cover.height < 440 ? 4 : 12

        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: 32
            height: 34
            Rectangle {
                x: 8; y: 1; width: 16; height: 21; radius: 8
                color: "transparent"; border.color: "#f4f5f7"; border.width: 2
            }
            Rectangle {
                x: 3; y: 13; width: 26; height: 19; radius: 4; color: "#f4f5f7"
                Rectangle {
                    anchors.centerIn: parent
                    width: 3; height: 6; radius: 2; color: "#222832"
                }
            }
        }

        Label {
            objectName: "lockClock"
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: Qt.formatTime(cover.now, "HH:mm")
            color: "#f4f5f7"
            font.weight: Font.Light
            font.pixelSize: Math.floor(Math.max(28, Math.min(width * 0.285, cover.height * 0.29, 180)))
        }

        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: cover.now.toLocaleDateString(Qt.locale(), Locale.LongFormat)
            color: "#e1e6ee"
            font.pixelSize: cover.height < 440 ? 16 : 20
            wrapMode: Text.Wrap
        }
    }

    GlassButton {
        id: openButton
        objectName: "openSignIn"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.min(40, parent.height * 0.06)
        width: Math.min(250, parent.width - 32)
        text: cover.ukrainianLabels ? "Проведіть вгору, щоб увійти" : qsTr("Swipe up to sign in")
        Accessible.name: cover.ukrainianLabels ? "Відкрити вхід" : qsTr("Open sign-in")
        Keys.onReturnPressed: cover.signInRequested()
        Keys.onEnterPressed: cover.signInRequested()
        onClicked: cover.signInRequested()
    }
}
