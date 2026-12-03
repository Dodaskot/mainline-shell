// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Button {
    id: control
    property bool prominent: false
    property bool daylight: false
    property string glyph
    property color glassTint: prominent ? "#fae5c7" : "#e4d7f6"
    property real corner: 12
    implicitHeight: daylight ? 40 : 50
    padding: daylight ? 8 : 10
    font.pixelSize: daylight ? 15 : 16
    font.weight: daylight && prominent ? Font.DemiBold : Font.Normal

    background: Loader {
        sourceComponent: control.daylight ? daylightBackground : darkBackground
        opacity: control.enabled ? 1 : 0.55
    }
    Component {
        id: darkBackground
        Rectangle {
            radius: 12
            color: control.prominent ? (control.down ? "#dc8845" : "#fca65c")
                                     : (control.down ? "#343b45" : "#262c34")
            border.width: control.visualFocus ? 2 : 1
            border.color: control.visualFocus ? "#ffac66" : "#58616e"
        }
    }
    Component {
        id: daylightBackground
        DaylightGlass {
            radius: control.corner
            topTint: Qt.tint(control.glassTint, control.down ? "#254a41e4" : "#47ffffff")
            bottomTint: Qt.tint(control.glassTint, control.hovered ? "#254a41e4" : "#225a86ad")
            focusBorder: control.visualFocus ? "#4a41e4" : "transparent"
        }
    }
    contentItem: Item {
        implicitWidth: caption.implicitWidth + (symbol.visible && caption.visible ? 29 : 0)
        implicitHeight: Math.max(caption.implicitHeight, symbol.visible ? symbol.height : 0)
        SignInIcon {
            id: symbol
            width: 22
            height: 22
            anchors.verticalCenter: parent.verticalCenter
            x: caption.visible ? 0 : (parent.width - width) / 2
            glyph: control.glyph
            visible: control.daylight && glyph.length > 0
        }
        Text {
            id: caption
            anchors.fill: parent
            anchors.leftMargin: symbol.visible ? 29 : 0
            visible: control.text.length > 0
            text: control.text
            font: control.font
            color: control.daylight ? "#1c1c2e" : (control.prominent ? "#231407" : "#f4f5f7")
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
