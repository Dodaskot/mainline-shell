// SPDX-License-Identifier: MIT
import QtQuick

// A Recovery tile without glass: one solid fill, a hairline and a soft shadow below.
Item {
    id: surface
    property real radius: 12
    property color fill: "#fefdff"
    property color edge: "transparent"
    property color focusBorder: "transparent"
    property color shadow: "#3a2f7a"
    property real elevation: 1
    property Gradient gradient: null

    Repeater {
        model: surface.elevation > 0 ? 4 : 0
        Rectangle {
            required property int index
            readonly property real spread: (index + 1) * 2.5 * surface.elevation
            x: -spread / 2
            y: -spread / 2 + 2 * surface.elevation + index
            width: surface.width + spread
            height: surface.height + spread
            radius: surface.radius + spread / 2
            color: Qt.rgba(surface.shadow.r, surface.shadow.g, surface.shadow.b, 0.035)
        }
    }
    Rectangle {
        anchors.fill: parent
        radius: surface.radius
        color: surface.fill
        gradient: surface.gradient
        border.width: surface.focusBorder.a > 0 ? 2 : (surface.edge.a > 0 ? 1 : 0)
        border.color: surface.focusBorder.a > 0 ? surface.focusBorder : surface.edge
    }
}
