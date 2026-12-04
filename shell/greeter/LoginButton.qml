// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

// A Recovery pill: the container tone, or the accent gradient for the action that signs in.
Button {
    id: control
    property bool prominent: false
    property string glyph
    property Tones tones: Tones { }
    property real corner: height / 2
    property color fill: tones.container
    implicitHeight: 44
    padding: 10
    font.pixelSize: 15
    font.weight: prominent ? Font.DemiBold : Font.Normal
    Accessible.name: text

    background: Item {
        opacity: control.enabled ? 1 : 0.55
        Rectangle {
            anchors.fill: parent
            anchors.margins: -4
            radius: control.corner + 4
            color: "transparent"
            border.width: 4
            border.color: Qt.rgba(control.tones.accent.r, control.tones.accent.g, control.tones.accent.b, 0.18)
            visible: control.hovered && control.enabled
        }
        Surface {
            anchors.fill: parent
            visible: !control.flat || control.down
            radius: control.corner
            elevation: control.flat ? 0 : 0.6
            shadow: control.tones.shadow
            fill: control.down ? Qt.tint(control.fill, Qt.rgba(control.tones.accent.r, control.tones.accent.g,
                                                                control.tones.accent.b, 0.22))
                               : control.flat ? Qt.rgba(control.tones.accent.r, control.tones.accent.g,
                                                         control.tones.accent.b, 0.14) : control.fill
            edge: control.prominent || control.flat ? "transparent" : control.tones.containerEdge
            gradient: control.prominent && control.enabled ? accentGradient : null
            focusBorder: control.visualFocus ? control.tones.accent : "transparent"
        }
        Rectangle {
            anchors.fill: parent
            radius: control.corner
            visible: control.flat && control.visualFocus
            color: "transparent"
            border.width: 2
            border.color: control.tones.accent
        }
        Gradient {
            id: accentGradient
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: control.tones.accentTop }
            GradientStop { position: 1; color: control.tones.accentBottom }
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
            x: caption.visible ? Math.max(0, (parent.width - caption.implicitWidth - 29) / 2) : (parent.width - width) / 2
            glyph: control.glyph
            ink: control.prominent && control.enabled ? control.tones.accentInk : control.tones.accent
            visible: glyph.length > 0
        }
        Text {
            id: caption
            anchors.fill: parent
            anchors.leftMargin: symbol.visible ? symbol.x + 29 : 0
            visible: control.text.length > 0
            text: control.text
            font: control.font
            color: control.prominent && control.enabled ? control.tones.accentInk : control.tones.ink
            horizontalAlignment: symbol.visible ? Text.AlignLeft : Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
