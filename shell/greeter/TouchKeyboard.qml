// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Column {
    id: keys
    property var field
    property bool symbols: false
    property bool shifted: false
    property bool ukrainian: Qt.locale().name.startsWith("uk")
    property bool ukrainianLabels: false
    property int keyHeight: 46
    property Tones tones: Tones { }
    spacing: 5

    readonly property var rows: symbols
        ? ["1234567890", "[]{}<>_+-=~\x60", "!@#$%^&*()", "\\|/:;\"',.?"]
        : (ukrainian ? ["1234567890", "йцукенгшщзхї", "фівапролджє", "ячсмитьбюґ"]
                     : ["1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"])

    function insertText(value) {
        if (!field) return
        if (field.selectionStart < field.selectionEnd)
            field.remove(field.selectionStart, field.selectionEnd)
        field.insert(field.cursorPosition, value)
        shifted = false
        field.forceActiveFocus()
    }

    function erase() {
        if (!field) return
        if (field.selectionStart < field.selectionEnd)
            field.remove(field.selectionStart, field.selectionEnd)
        else if (field.cursorPosition > 0) {
            const position = field.cursorPosition
            const last = field.text.charCodeAt(position - 1)
            const width = last >= 0xdc00 && last <= 0xdfff && position > 1 ? 2 : 1
            field.remove(position - width, position)
        }
        field.forceActiveFocus()
    }

    Repeater {
        model: keys.rows
        delegate: Row {
            id: row
            required property string modelData
            width: keys.width
            spacing: 4
            Repeater {
                model: row.modelData.split("")
                delegate: LoginButton {
                    tones: keys.tones
                    fill: keys.tones.dark ? keys.tones.key : "#ffffff"
                    corner: 10
                    required property string modelData
                    objectName: "key-" + modelData
                    text: keys.shifted && !keys.symbols ? modelData.toUpperCase() : modelData
                    width: (row.width - (row.modelData.length - 1) * row.spacing) / row.modelData.length
                    height: keys.keyHeight
                    padding: 0
                    focusPolicy: Qt.NoFocus
                    onClicked: keys.insertText(text)
                }
            }
        }
    }

    Row {
        id: actions
        width: keys.width
        height: keys.keyHeight + 4
        spacing: 5
        LoginButton {
            tones: keys.tones
            corner: 12
            width: (parent.width - 20) / 5
            height: actions.height
            text: keys.symbols ? "abc" : "#+="
            Accessible.name: keys.symbols ? (keys.ukrainianLabels ? "Літери" : qsTr("Letters"))
                                          : (keys.ukrainianLabels ? "Символи" : qsTr("Symbols"))
            focusPolicy: Qt.NoFocus
            onClicked: { keys.symbols = !keys.symbols; keys.shifted = false }
        }
        LoginButton {
            tones: keys.tones
            corner: 12
            width: (parent.width - 20) / 5
            height: actions.height
            text: keys.ukrainian ? "UK" : "EN"
            Accessible.name: keys.ukrainian ? (keys.ukrainianLabels ? "Українська клавіатура" : qsTr("Ukrainian keyboard"))
                                            : (keys.ukrainianLabels ? "Англійська клавіатура" : qsTr("English keyboard"))
            focusPolicy: Qt.NoFocus
            onClicked: { keys.ukrainian = !keys.ukrainian; keys.symbols = false }
        }
        LoginButton {
            tones: keys.tones
            corner: 12
            width: (parent.width - 20) / 5
            height: actions.height
            text: keys.ukrainianLabels ? "Регістр" : qsTr("Shift")
            prominent: keys.shifted
            enabled: !keys.symbols
            focusPolicy: Qt.NoFocus
            onClicked: keys.shifted = !keys.shifted
        }
        LoginButton {
            tones: keys.tones
            corner: 12
            width: (parent.width - 20) / 5
            height: actions.height
            text: keys.ukrainianLabels ? "Пробіл" : qsTr("Space")
            focusPolicy: Qt.NoFocus
            onClicked: keys.insertText(" ")
        }
        LoginButton {
            tones: keys.tones
            corner: 12
            width: (parent.width - 20) / 5
            height: actions.height
            text: "⌫"
            Accessible.name: keys.ukrainianLabels ? "Стерти" : qsTr("Backspace")
            focusPolicy: Qt.NoFocus
            onClicked: keys.erase()
        }
    }
}
