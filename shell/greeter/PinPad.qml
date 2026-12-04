// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// Recovery's password pad (ui/recovery_ui.c render_lock_prompt): round digit keys, the full
// keyboard one tap away, Cancel turning into Delete once something is typed.
Grid {
    id: pad
    property Tones tones: Tones { }
    property real keySize: 76
    property bool typed: false
    property bool ukrainianLabels: false
    property string keyboardObjectName: "showKeyboard"
    signal digit(string value)
    signal erase()
    signal cancel()
    signal keyboard()
    columns: 3
    columnSpacing: Math.round(keySize * 0.34)
    rowSpacing: Math.round(keySize * 0.18)

    component Key: AbstractButton {
        id: key
        width: pad.keySize
        height: pad.keySize
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        Accessible.name: text
        background: Item {
            Rectangle {
                anchors.fill: parent
                anchors.margins: -4
                radius: width / 2
                color: "transparent"
                border.width: 4
                border.color: Qt.rgba(pad.tones.accent.r, pad.tones.accent.g, pad.tones.accent.b, 0.20)
                visible: key.hovered && key.enabled
            }
            Surface {
                anchors.fill: parent
                radius: width / 2
                elevation: 1.2
                shadow: pad.tones.shadow
                fill: key.down ? pad.tones.accent : pad.tones.key
                focusBorder: key.visualFocus ? pad.tones.accent : "transparent"
            }
        }
        contentItem: Text {
            text: key.text
            color: key.down ? pad.tones.accentInk : pad.tones.ink
            font.pixelSize: Math.round(pad.keySize * 0.44)
            font.weight: Font.Light
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        Keys.onReturnPressed: clicked()
        Keys.onSpacePressed: clicked()
    }

    component Side: AbstractButton {
        id: side
        property string glyph
        property string caption
        width: pad.keySize
        height: pad.keySize
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.Button
        background: Rectangle {
            radius: width / 2
            color: side.down || side.hovered
                   ? Qt.rgba(pad.tones.accent.r, pad.tones.accent.g, pad.tones.accent.b, 0.14) : "transparent"
            border.width: side.visualFocus ? 2 : 0
            border.color: pad.tones.accent
        }
        contentItem: Column {
            spacing: 4
            Item { width: 1; height: Math.max(0, (side.height - icon.height - (label.visible ? label.height + 4 : 0)) / 2 - 2) }
            SignInIcon {
                id: icon
                anchors.horizontalCenter: parent.horizontalCenter
                width: side.glyph.length ? 26 : 0
                height: width
                glyph: side.glyph
                ink: pad.tones.ink
            }
            Text {
                id: label
                width: side.width + 24
                x: -12
                visible: side.caption.length > 0
                text: side.caption
                color: pad.tones.ink
                font.pixelSize: 14
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
        }
    }

    Repeater {
        model: 9
        Key {
            required property int index
            objectName: "pin-" + (index + 1)
            text: String(index + 1)
            onClicked: pad.digit(text)
        }
    }
    Side {
        objectName: pad.keyboardObjectName
        glyph: "keyboard"
        caption: pad.ukrainianLabels ? "Клавіатура" : qsTr("Keyboard")
        Accessible.name: caption
        onClicked: pad.keyboard()
    }
    Key {
        objectName: "pin-0"
        text: "0"
        onClicked: pad.digit(text)
    }
    Side {
        objectName: "pinSide"
        glyph: pad.typed ? "erase" : ""
        caption: pad.typed ? "" : (pad.ukrainianLabels ? "Скасувати" : qsTr("Cancel"))
        Accessible.name: pad.typed ? (pad.ukrainianLabels ? "Стерти" : qsTr("Backspace")) : caption
        onClicked: pad.typed ? pad.erase() : pad.cancel()
    }
}
