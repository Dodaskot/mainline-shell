// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Button {
    id: control
    property bool prominent: false
    implicitHeight: 50
    padding: 10
    font.pixelSize: 16

    background: Rectangle {
        radius: 12
        color: control.prominent ? (control.down ? "#dc8845" : "#fca65c")
                                 : (control.down ? "#343b45" : "#262c34")
        border.width: control.visualFocus ? 2 : 1
        border.color: control.visualFocus ? "#ffac66" : "#58616e"
        opacity: control.enabled ? 1 : 0.55
    }
    contentItem: Text {
        text: control.text
        font: control.font
        color: control.prominent ? "#231407" : "#f4f5f7"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
