// SPDX-License-Identifier: MIT
import QtQuick

// The sign-in screen's colors, from the shell's Daylight and Graphite themes (ui/theme.h).
QtObject {
    property bool dark: false
    readonly property color ink: dark ? "#f4f5f7" : "#1c1c2e"
    readonly property color muted: dark ? "#a0a8b5" : "#58586e"
    readonly property color accent: dark ? "#ff9a4b" : "#4a41e4"
    readonly property color accentInk: dark ? "#2b1605" : "#ffffff"
    readonly property color accentTop: dark ? "#ffa75c" : "#6f4ef5"
    readonly property color accentBottom: dark ? "#e0662f" : "#283dde"
    readonly property color panel: dark ? "#f2191c21" : "#f0fefdff"
    readonly property color field: dark ? "#22262d" : "#eef0ff"
    readonly property color container: dark ? "#282c34" : "#dde4ff"
    readonly property color containerEdge: dark ? "#343943" : "#c6d0fa"
    readonly property color key: dark ? "#2c3038" : "#d6dcff"
    readonly property color line: dark ? "#2f343c" : "#d5d5eb"
    readonly property color shadow: dark ? "#000000" : "#3a2f7a"
    readonly property color danger: dark ? "#ff8b8b" : "#c51d28"
    readonly property color tint: dark ? "#ff9a4b" : "#9686f6"
    readonly property color iconTile: dark ? "#302219" : "#dbe3ff"
}
