// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls

Item {
    id: root
    width: 800
    height: 600

    property var displayManager: typeof sddm === "undefined" ? null : sddm
    property var users: typeof userModel === "undefined" ? null : userModel
    property var sessions: typeof sessionModel === "undefined" ? null : sessionModel
    property string profile: typeof config === "undefined" ? "auto" : config.stringValue("Profile")
    readonly property bool portraitPhone: width < 600 && width < height
    property bool seenPortraitPhone: false
    onPortraitPhoneChanged: if (portraitPhone) seenPortraitPhone = true
    readonly property bool mobileProfile: profile === "mobile" ||
                                          (profile !== "desktop" && (portraitPhone || seenPortraitPhone))
    property bool signInOpen: false
    readonly property bool showingCover: mobileProfile && !signInOpen
    onShowingCoverChanged: Qt.callLater(updateFocus)
    readonly property bool ukrainianLabels: Qt.locale().name.startsWith("uk")
    readonly property bool compact: width >= 480 && height < 520
    readonly property int pageMargin: compact ? 12 : 16
    property var keyboardField: password
    property bool useSystemStatus: typeof config !== "undefined" && config.boolValue("SystemStatus")
    property var systemStatus: statusProvider.item ? statusProvider.item.snapshot : ({})

    component LoginSelect: ComboBox {
        id: selector
        height: 50
        font.pixelSize: 17
        palette.button: "#252b34"
        palette.buttonText: "#f4f5f7"
        palette.window: "#1d232c"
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
    property bool preferManualUser: false
    readonly property bool manualUser: preferManualUser || account.count === 0
    property bool showKeys: false
    onShowKeysChanged: if (showKeys) bringKeysIntoView.restart()
    property string resultText: ""
    readonly property string accountName: manualUser ? userName.text.trim()
                                                     : String(account.currentValue || "")
    readonly property bool canSignIn: displayManager !== null && !showingCover && !submitting &&
                                     accountName.length > 0 && session.currentIndex >= 0 &&
                                     session.currentIndex < session.count

    function savedIndex(model, count) {
        if (count === 0) return -1
        const index = model ? model.lastIndex : -1
        return Number.isInteger(index) && index >= 0 && index < count ? index : 0
    }

    function updateFocus() {
        if (showingCover) cover.focusAction()
        else if (manualUser) userName.forceActiveFocus()
        else password.forceActiveFocus()
    }

    function closeSignIn() {
        if (submitting) return
        password.clear()
        resultText = ""
        showKeys = false
        signInOpen = false
    }

    function signIn() {
        if (!canSignIn) return
        submitting = true
        resultText = ""
        try {
            displayManager.login(accountName, password.text, session.currentIndex)
        } finally {
            password.clear()
        }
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
            if (!root.showingCover) password.forceActiveFocus()
        }
        function onLoginSucceeded() {
            root.resultText = ""
            password.clear()
        }
    }

    Loader {
        id: statusProvider
        active: root.useSystemStatus
        asynchronous: true
        source: "providers/HardwareStatus.qml"
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: "#222832" }
            GradientStop { position: 0.56; color: "#11151b" }
            GradientStop { position: 1; color: "#080a0e" }
        }
    }
    StatusRow {
        id: statusRow
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        now: root.now
        showClock: !root.showingCover
        ukrainianLabels: root.ukrainianLabels
        hardware: root.systemStatus
    }

    LockCover {
        id: cover
        objectName: "lockCover"
        anchors { top: statusRow.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        now: root.now
        ukrainianLabels: root.ukrainianLabels
        visible: root.showingCover
        onSignInRequested: root.signInOpen = true
    }

    Flickable {
        id: page
        objectName: "scrollPage"
        anchors.top: statusRow.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        contentWidth: width
        contentHeight: Math.max(height, stack.height + 2 * root.pageMargin)
        clip: true
        visible: !root.showingCover
        boundsBehavior: Flickable.StopAtBounds
        onHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        Keys.onEscapePressed: event => {
            if (root.showKeys && !root.submitting) {
                root.showKeys = false
                page.contentY = 0
            } else if (root.mobileProfile) {
                root.closeSignIn()
            } else {
                event.accepted = false
            }
        }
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

                    GlassButton {
                        objectName: "backToClock"
                        width: 44
                        height: 38
                        visible: root.mobileProfile
                        enabled: !root.submitting
                        text: "←"
                        Accessible.name: root.ukrainianLabels ? "Назад до годинника" : qsTr("Back to clock")
                        onClicked: root.closeSignIn()
                    }

                    Item {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 44
                        height: 40
                        visible: !root.mobileProfile && !root.compact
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
                        visible: !root.mobileProfile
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
                                currentIndex: root.savedIndex(root.users, count)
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
                                objectName: "otherUser"
                                onClicked: {
                                    root.preferManualUser = !root.manualUser
                                    root.resultText = ""
                                    password.clear()
                                    root.updateFocus()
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
                                currentIndex: root.savedIndex(root.sessions, count)
                                Accessible.name: root.ukrainianLabels ? "Сеанс" : qsTr("Session")
                                onActivated: { password.clear(); root.resultText = "" }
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
                                    if (root.compact || root.width < 380)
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

    Component.onCompleted: updateFocus()
}
