// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Item {
    id: root
    width: 800
    height: 600

    property var displayManager: sddm
    property var users: userModel
    property var sessions: sessionModel
    readonly property bool ukrainianLabels: Qt.locale().name.startsWith("uk")
    readonly property bool compact: width >= 480 && height < 520
    readonly property int pageMargin: compact ? 12 : 16
    property var keyboardField: password

    component LoginSelect: ComboBox {
        id: selector
        height: 50
        font.pixelSize: 17
        palette.button: "#252b34"
        palette.buttonText: "#f4f5f7"
        palette.base: "#262c34"
        palette.text: "#f4f5f7"
        palette.highlight: "#fca65c"
        palette.highlightedText: "#231407"
        background: Rectangle {
            radius: 11
            color: selector.down ? "#343b45" : "#1d232c"
            border.width: selector.visualFocus ? 2 : 1
            border.color: selector.visualFocus ? "#fca65c" : "#58616e"
        }
        indicator: Canvas {
            x: selector.width - width - 14
            y: (selector.height - height) / 2
            width: 14
            height: 8
            onPaint: {
                const pen = getContext("2d")
                pen.strokeStyle = "#d3d8e0"
                pen.lineWidth = 2
                pen.lineCap = "round"
                pen.lineJoin = "round"
                pen.beginPath()
                pen.moveTo(2, 2)
                pen.lineTo(7, 6)
                pen.lineTo(12, 2)
                pen.stroke()
            }
        }
    }

    component LoginField: TextField {
        id: field
        height: 52
        color: "#f4f5f7"
        placeholderTextColor: "#aeb7c5"
        selectionColor: "#fca65c"
        selectedTextColor: "#231407"
        font.pixelSize: 17
        background: Rectangle {
            radius: 11
            color: "#1d232c"
            border.width: field.activeFocus ? 2 : 1
            border.color: field.activeFocus ? "#fca65c" : "#58616e"
        }
    }

    property date now: new Date()
    property bool submitting: false
    property bool manualUser: false
    property bool showKeys: false
    onShowKeysChanged: if (showKeys) bringKeysIntoView.restart()
    property string resultText: ""
    readonly property string accountName: manualUser ? userName.text.trim()
                                                     : String(account.currentValue || "")
    readonly property bool canSignIn: !submitting && accountName.length > 0 &&
                                     session.currentIndex >= 0

    function signIn() {
        if (!canSignIn) return
        submitting = true
        resultText = ""
        displayManager.login(accountName, password.text, session.currentIndex)
        password.clear()
    }

    Timer {
        interval: 60000 - root.now.getTime() % 60000
        repeat: true
        running: true
        onTriggered: root.now = new Date()
    }

    Connections {
        target: root.displayManager
        function onLoginFailed() {
            root.submitting = false
            root.resultText = (root.ukrainianLabels ? "Не вдалося увійти" : qsTr("Sign-in failed"))
            password.clear()
            password.forceActiveFocus()
        }
        function onLoginSucceeded() {
            root.resultText = ""
            password.clear()
        }
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: "#222832" }
            GradientStop { position: 0.56; color: "#11151b" }
            GradientStop { position: 1; color: "#080a0e" }
        }
    }
    Rectangle {
        id: status
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 52
        color: "#cc12151b"
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10
            Canvas {
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24
                onPaint: {
                    const pen = getContext("2d")
                    const unit = width / 48
                    pen.clearRect(0, 0, width, height)
                    pen.strokeStyle = "#fca65c"
                    pen.lineWidth = 3 * unit
                    pen.lineCap = "round"
                    pen.lineJoin = "round"
                    pen.beginPath()
                    pen.moveTo(24 * unit, 7 * unit)
                    pen.lineTo(42 * unit, 16 * unit)
                    pen.lineTo(24 * unit, 25 * unit)
                    pen.lineTo(6 * unit, 16 * unit)
                    pen.closePath()
                    pen.moveTo(6 * unit, 25 * unit)
                    pen.lineTo(24 * unit, 34 * unit)
                    pen.lineTo(42 * unit, 25 * unit)
                    pen.moveTo(6 * unit, 34 * unit)
                    pen.lineTo(24 * unit, 43 * unit)
                    pen.lineTo(42 * unit, 34 * unit)
                    pen.stroke()
                }
            }
            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: Qt.formatTime(root.now, "HH:mm")
                color: "#f4f5f7"
                font.pixelSize: 17
            }
        }
    }

    Flickable {
        id: page
        objectName: "scrollPage"
        anchors.top: status.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        contentWidth: width
        contentHeight: Math.max(height, stack.height + 2 * root.pageMargin)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        onHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        ScrollBar.vertical: ScrollBar { }

        Column {
            id: stack
            width: Math.min(page.width - 32, root.showKeys ? 520 : 448)
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(root.pageMargin, (page.height - height) / 2)
            spacing: root.compact ? 8 : 12

            Rectangle {
                id: card
                width: parent.width
                height: form.height + 2 * root.pageMargin
                radius: 24
                gradient: Gradient {
                    GradientStop { position: 0; color: "#323a46" }
                    GradientStop { position: 1; color: "#181d24" }
                }
                border.color: "#58616e"

                Column {
                    id: form
                    x: 16
                    y: root.pageMargin
                    width: card.width - 32
                    spacing: 8

                    Item {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 44
                        height: 40
                        visible: !root.compact
                        Rectangle {
                            x: 11; y: 2; width: 22; height: 25; radius: 11
                            color: "transparent"; border.color: "#fca65c"; border.width: 3
                        }
                        Rectangle {
                            x: 6; y: 18; width: 32; height: 20; radius: 4; color: "#fca65c"
                            Rectangle {
                                anchors.centerIn: parent
                                width: 4; height: 8; radius: 2; color: "#25170c"
                            }
                        }
                    }
                    Label {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: root.now.toLocaleDateString(Qt.locale(), Locale.LongFormat)
                        color: "#d3d8e0"
                        font.pixelSize: 15
                        wrapMode: Text.Wrap
                    }

                    Grid {
                        id: selectors
                        width: parent.width
                        columns: root.compact ? 2 : 1
                        spacing: 8
                        readonly property real columnWidth: (width - spacing * (columns - 1)) / columns

                        Column {
                            width: selectors.columnWidth
                            spacing: 8
                            Label {
                                text: root.ukrainianLabels ? "Користувач" : qsTr("User")
                                color: "#f4f5f7"
                            }
                            LoginSelect {
                                id: account
                                objectName: "account"
                                width: parent.width
                                visible: !root.manualUser
                                enabled: !root.submitting
                                model: root.users
                                textRole: "name"
                                valueRole: "name"
                                currentIndex: count > 0 ? Math.max(0, root.users.lastIndex) : -1
                                Accessible.name: root.ukrainianLabels ? "Користувач" : qsTr("User")
                                onActivated: { password.clear(); root.resultText = "" }
                            }
                            LoginField {
                                id: userName
                                objectName: "userName"
                                width: parent.width
                                height: 50
                                visible: root.manualUser
                                enabled: !root.submitting
                                placeholderText: root.ukrainianLabels ? "Ім’я користувача" : qsTr("User name")
                                Accessible.name: placeholderText
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                onActiveFocusChanged: if (activeFocus) root.keyboardField = userName
                                onAccepted: password.forceActiveFocus()
                            }
                            GlassButton {
                                width: parent.width
                                text: root.manualUser
                                      ? (root.ukrainianLabels ? "Список користувачів" : qsTr("Account list"))
                                      : (root.ukrainianLabels ? "Інший користувач" : qsTr("Other user"))
                                visible: account.count > 0
                                enabled: !root.submitting
                                onClicked: {
                                    root.manualUser = !root.manualUser
                                    root.resultText = ""
                                    password.clear()
                                    if (root.manualUser) userName.forceActiveFocus()
                                    else password.forceActiveFocus()
                                }
                            }
                        }
                        Column {
                            width: selectors.columnWidth
                            spacing: 8
                            Label {
                                text: root.ukrainianLabels ? "Сеанс" : qsTr("Session")
                                color: "#f4f5f7"
                            }
                            LoginSelect {
                                id: session
                                objectName: "session"
                                width: parent.width
                                enabled: !root.submitting
                                model: root.sessions
                                textRole: "name"
                                currentIndex: count > 0 ? Math.max(0, root.sessions.lastIndex) : -1
                                Accessible.name: root.ukrainianLabels ? "Сеанс" : qsTr("Session")
                            }
                        }
                    }

                    Grid {
                        id: credentials
                        width: parent.width
                        columns: root.compact && root.showKeys ? 2 : 1
                        spacing: 8
                        readonly property real columnWidth: (width - spacing * (columns - 1)) / columns

                        Column {
                            width: credentials.columnWidth
                            spacing: 8
                            LoginField {
                                id: password
                                objectName: "password"
                                width: parent.width
                                enabled: !root.submitting
                                echoMode: TextInput.Password
                                passwordMaskDelay: 0
                                placeholderText: root.ukrainianLabels ? "Пароль" : qsTr("Password")
                                Accessible.name: placeholderText
                                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                                onActiveFocusChanged: if (activeFocus) root.keyboardField = password
                                onAccepted: root.signIn()
                            }
                            Label {
                                width: parent.width
                                text: root.resultText
                                visible: text.length > 0
                                color: "#ffb79c"
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.AlertMessage
                            }
                        }

                        Row {
                            width: credentials.columnWidth
                            spacing: 8
                            GlassButton {
                                objectName: "showKeyboard"
                                width: (parent.width - parent.spacing) / 2
                                text: {
                                    if (!root.showKeys)
                                        return root.ukrainianLabels ? "Клавіатура" : qsTr("Keyboard")
                                    if (root.compact)
                                        return root.ukrainianLabels ? "Сховати" : qsTr("Hide")
                                    return root.ukrainianLabels ? "Сховати клавіатуру" : qsTr("Hide keyboard")
                                }
                                Accessible.name: root.showKeys
                                                 ? (root.ukrainianLabels ? "Сховати клавіатуру" : qsTr("Hide keyboard"))
                                                 : text
                                enabled: !root.submitting
                                onClicked: {
                                    root.showKeys = !root.showKeys
                                    if (root.showKeys) root.keyboardField.forceActiveFocus()
                                }
                            }
                            GlassButton {
                                objectName: "signIn"
                                width: (parent.width - parent.spacing) / 2
                                text: root.submitting
                                      ? (root.ukrainianLabels ? "Вхід…" : qsTr("Signing in…"))
                                      : (root.ukrainianLabels ? "Увійти" : qsTr("Sign in"))
                                prominent: true
                                enabled: root.canSignIn
                                onClicked: root.signIn()
                            }
                        }
                    }
                }
            }

            TouchKeyboard {
                objectName: "touchKeyboard"
                width: stack.width
                visible: root.showKeys
                enabled: !root.submitting
                field: root.keyboardField
                ukrainianLabels: root.ukrainianLabels
                keyHeight: root.compact ? 39 : 46
            }
        }
        Timer {
            id: bringKeysIntoView
            interval: 0
            onTriggered: page.contentY = Math.max(0, page.contentHeight - page.height)
        }
    }

    Component.onCompleted: {
        manualUser = account.count === 0
        if (manualUser) userName.forceActiveFocus()
        else password.forceActiveFocus()
    }
}
