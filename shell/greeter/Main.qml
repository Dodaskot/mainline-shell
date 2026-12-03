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
    readonly property bool daylight: !mobileProfile
    onDaylightChanged: if (!daylight) revealPassword = false
    readonly property color ink: daylight ? "#1c1c2e" : "#f4f5f7"
    readonly property color muted: daylight ? "#58586e" : "#aeb7c5"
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
        property bool centered: false
        property string glyph
        height: root.daylight ? 40 : 50
        font.pixelSize: root.daylight ? (centered ? 22 : 15) : 17
        font.weight: root.daylight && centered ? Font.DemiBold : Font.Normal
        leftPadding: root.daylight && glyph.length ? 40 : 12
        rightPadding: root.daylight ? 34 : 32
        palette.button: root.daylight ? "#d9e8f4" : "#252b34"
        palette.buttonText: root.ink
        palette.window: root.daylight ? "#ece9f8" : "#1d232c"
        palette.base: root.daylight ? "#ece9f8" : "#262c34"
        palette.text: root.ink
        palette.highlight: root.daylight ? "#4a41e4" : "#fca65c"
        palette.highlightedText: root.daylight ? "#ffffff" : "#231407"
        background: Loader {
            sourceComponent: root.daylight ? selectGlass : selectDark
        }
        Component {
            id: selectDark
            Rectangle {
                radius: 11
                color: selector.down ? "#343b45" : "#1d232c"
                border.width: selector.visualFocus ? 2 : 1
                border.color: selector.visualFocus ? "#fca65c" : "#58616e"
            }
        }
        Component {
            id: selectGlass
            DaylightGlass {
                opacity: !selector.centered || selector.down || selector.hovered || selector.visualFocus ? 1 : 0
                radius: 12
                topTint: selector.centered ? "#dce9f7ff" : "#efdbf6fd"
                bottomTint: selector.centered ? "#dbcedef3" : "#dfbaf0f6"
                focusBorder: selector.visualFocus ? "#4a41e4" : "transparent"
            }
        }
        popup.background: Loader {
            sourceComponent: root.daylight ? daylightOptions : darkOptions
        }
        Component {
            id: daylightOptions
            DaylightGlass {
                radius: 12
                topTint: "#f6f0eafa"
                bottomTint: "#f4d0e7f2"
            }
        }
        Component {
            id: darkOptions
            Rectangle { color: selector.palette.window }
        }
        contentItem: Text {
            text: selector.displayText
            color: root.ink
            font: selector.font
            horizontalAlignment: root.daylight && selector.centered ? Text.AlignHCenter : Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        indicator: SignInIcon {
            x: selector.width - width - 14
            y: (selector.height - height) / 2
            width: 20
            height: 20
            glyph: "chevron"
            ink: root.daylight ? "#4a41e4" : "#d3d8e0"
        }
        SignInIcon {
            x: 11
            anchors.verticalCenter: selector.verticalCenter
            visible: root.daylight && selector.glyph.length > 0
            glyph: selector.glyph
        }
    }

    component LoginField: TextField {
        id: field
        height: root.daylight ? 40 : 52
        color: root.ink
        placeholderTextColor: root.muted
        selectionColor: root.daylight ? "#4a41e4" : "#fca65c"
        selectedTextColor: root.daylight ? "#ffffff" : "#231407"
        font.pixelSize: root.daylight ? 15 : 17
        background: Loader {
            sourceComponent: root.daylight ? fieldGlass : fieldDark
        }
        Component {
            id: fieldDark
            Rectangle {
                radius: 11
                color: "#1d232c"
                border.width: field.activeFocus ? 2 : 1
                border.color: field.activeFocus ? "#fca65c" : "#58616e"
            }
        }
        Component {
            id: fieldGlass
            DaylightGlass {
                radius: 15
                topTint: "#f1f1eafd"
                bottomTint: "#dfcbd6f3"
                focusBorder: field.activeFocus ? "#4a41e4" : "transparent"
            }
        }
    }

    property date now: new Date()
    property bool submitting: false
    property bool preferManualUser: false
    readonly property bool manualUser: preferManualUser || account.count === 0
    property bool showKeys: false
    property bool revealPassword: false
    onShowKeysChanged: if (showKeys) bringKeysIntoView.restart()
    property string resultText: ""
    readonly property string accountName: manualUser ? userName.text.trim()
                                                     : String(account.currentValue || "")
    readonly property bool canSignIn: displayManager !== null && !showingCover && !submitting &&
                                     accountName.length > 0 && session.currentIndex >= 0 &&
                                     session.currentIndex < session.count
    readonly property bool canSuspend: Boolean(displayManager && displayManager.canSuspend)
    readonly property bool canRestart: Boolean(displayManager && displayManager.canReboot)
    readonly property bool canPowerOff: Boolean(displayManager && displayManager.canPowerOff)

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
        clearPassword()
        resultText = ""
        showKeys = false
        signInOpen = false
    }

    function clearPassword() {
        revealPassword = false
        password.clear()
    }

    function signIn() {
        if (!canSignIn) return
        submitting = true
        resultText = ""
        try {
            displayManager.login(accountName, password.text, session.currentIndex)
        } finally {
            clearPassword()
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
            root.clearPassword()
            if (!root.showingCover) password.forceActiveFocus()
        }
        function onLoginSucceeded() {
            root.resultText = ""
            root.clearPassword()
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
        visible: !root.daylight
        gradient: Gradient {
            GradientStop { position: 0; color: "#222832" }
            GradientStop { position: 0.56; color: "#11151b" }
            GradientStop { position: 1; color: "#080a0e" }
        }
    }
    DaylightBackdrop {
        anchors.fill: parent
        visible: root.daylight
    }
    StatusRow {
        id: statusRow
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        now: root.now
        showClock: !root.daylight && !root.showingCover
        showIdentity: !root.daylight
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
        anchors.top: root.daylight && !root.useSystemStatus ? parent.top : statusRow.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.daylight && power.visible && root.width < 600 && root.height < 520 ? 56 : 0
        contentWidth: width
        contentHeight: Math.max(height, stack.height + 2 * root.pageMargin)
        clip: true
        visible: !root.showingCover
        boundsBehavior: Flickable.StopAtBounds
        onHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        onContentHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        function revealFocus(item) {
            if (!root.daylight || root.showKeys || !item)
                return

            let ancestor = item
            while (ancestor && ancestor !== contentItem)
                ancestor = ancestor.parent
            if (!ancestor)
                return

            const top = item.mapToItem(contentItem, 0, 0).y
            const bottom = top + item.height
            if (top < contentY + root.pageMargin)
                contentY = Math.max(0, top - root.pageMargin)
            else if (bottom > contentY + height - root.pageMargin)
                contentY = Math.min(contentHeight - height, bottom - height + root.pageMargin)
        }
        Connections {
            target: root.Window.window
            function onActiveFocusItemChanged() {
                Qt.callLater(page.revealFocus, target.activeFocusItem)
            }
        }
        Keys.onEscapePressed: event => {
            if (root.showKeys && !root.submitting) {
                root.showKeys = false
                page.contentY = 0
            } else if (root.revealPassword) {
                root.revealPassword = false
            } else if (root.mobileProfile) {
                root.closeSignIn()
            } else {
                event.accepted = false
            }
        }
        ScrollBar.vertical: ScrollBar { }

        Column {
            id: stack
            width: Math.max(0, Math.min(page.width - 32, root.daylight || root.showKeys ? 520 : 448))
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(root.pageMargin, (page.height - height) / 2 -
                        (desktopTime.visible ? Math.min(42, (page.height - height) * 0.1) : 0))
            spacing: root.daylight ? 18 : (root.compact ? 8 : 12)

            Column {
                id: desktopTime
                width: parent.width
                visible: root.daylight && page.height >= 440 && !root.showKeys
                spacing: 4
                Label {
                    objectName: "desktopClock"
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: Qt.formatTime(root.now, "HH:mm")
                    color: root.ink
                    font.pixelSize: 64
                    font.weight: Font.Light
                }
                Label {
                    objectName: "desktopDate"
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: root.now.toLocaleDateString(Qt.locale(), Locale.LongFormat)
                    color: root.muted
                    font.pixelSize: 16
                    wrapMode: Text.Wrap
                }
            }

            Rectangle {
                id: card
                objectName: "loginCard"
                readonly property int formInset: root.daylight && width >= 416 ? 24 : 16
                anchors.horizontalCenter: parent.horizontalCenter
                width: root.daylight ? Math.min(448, parent.width) : parent.width
                height: form.height + 2 * root.pageMargin
                radius: root.daylight ? 26 : 24
                gradient: Gradient {
                    GradientStop { position: 0; color: root.daylight ? "transparent" : "#323a46" }
                    GradientStop { position: 1; color: root.daylight ? "transparent" : "#181d24" }
                }
                border.color: root.daylight ? "transparent" : "#58616e"

                DaylightGlass {
                    anchors.fill: parent
                    visible: root.daylight
                    radius: card.radius
                    deepRim: true
                    topTint: "#e7eadbf9"
                    bottomTint: "#dfc4e7ef"
                }

                Column {
                    id: form
                    x: card.formInset
                    y: root.pageMargin
                    width: card.width - 2 * card.formInset
                    spacing: root.daylight ? 12 : 8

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
                        width: 76
                        height: 76
                        visible: root.daylight && page.height >= 440 && !root.compact
                        DaylightGlass {
                            anchors.fill: parent
                            radius: width / 2
                            deepRim: true
                            topTint: "#e8eadcfa"
                            bottomTint: "#dfbfe2f5"
                        }
                        SignInIcon {
                            anchors.centerIn: parent
                            width: 42
                            height: 42
                            glyph: "account"
                        }
                    }

                    Grid {
                        id: selectors
                        width: parent.width
                        columns: !root.daylight && root.compact ? 2 : 1
                        spacing: 8
                        readonly property real columnWidth: (width - spacing * (columns - 1)) / columns

                        Column {
                            width: selectors.columnWidth
                            spacing: 8
                            Label {
                                text: root.ukrainianLabels ? "Користувач" : qsTr("User")
                                color: root.ink
                                visible: !root.daylight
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
                                centered: true
                                Accessible.name: root.ukrainianLabels ? "Користувач" : qsTr("User")
                                onActivated: { root.clearPassword(); root.resultText = "" }
                            }
                            LoginField {
                                id: userName
                                objectName: "userName"
                                width: parent.width
                                height: root.daylight ? 40 : 50
                                visible: root.manualUser
                                enabled: !root.submitting
                                placeholderText: root.ukrainianLabels ? "Ім’я користувача" : qsTr("User name")
                                Accessible.name: placeholderText
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                onActiveFocusChanged: if (activeFocus) root.keyboardField = userName
                                onAccepted: password.forceActiveFocus()
                            }
                            GlassButton {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: root.daylight ? Math.min(188, parent.width) : parent.width
                                daylight: root.daylight
                                text: root.manualUser
                                      ? (root.ukrainianLabels ? "Список користувачів" : qsTr("Account list"))
                                      : (root.ukrainianLabels ? "Інший користувач" : qsTr("Other user"))
                                visible: account.count > 0
                                enabled: !root.submitting
                                objectName: "otherUser"
                                onClicked: {
                                    root.preferManualUser = !root.manualUser
                                    root.resultText = ""
                                    root.clearPassword()
                                    root.updateFocus()
                                }
                            }
                        }
                        Column {
                            parent: root.daylight ? desktopSessionSlot : selectors
                            width: root.daylight ? desktopSessionSlot.width : selectors.columnWidth
                            spacing: 8
                            Label {
                                text: root.ukrainianLabels ? "Сеанс" : qsTr("Session")
                                color: root.ink
                                visible: !root.daylight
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
                                glyph: "session"
                                onActivated: { root.clearPassword(); root.resultText = "" }
                            }
                        }
                    }

                    Grid {
                        id: credentials
                        width: parent.width
                        columns: !root.daylight && root.compact && root.showKeys ? 2 : 1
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
                                leftPadding: root.daylight ? 42 : padding
                                rightPadding: root.daylight ? 48 : padding
                                echoMode: root.daylight && root.revealPassword ? TextInput.Normal : TextInput.Password
                                passwordMaskDelay: 0
                                placeholderText: root.ukrainianLabels ? "Пароль" : qsTr("Password")
                                Accessible.name: placeholderText
                                inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                                onActiveFocusChanged: if (activeFocus) root.keyboardField = password
                                onAccepted: root.signIn()

                                SignInIcon {
                                    x: 12
                                    anchors.verticalCenter: password.verticalCenter
                                    visible: root.daylight
                                    glyph: "lock"
                                }
                                GlassButton {
                                    id: visibilityToggle
                                    objectName: "revealPassword"
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 40
                                    height: 40
                                    daylight: true
                                    glyph: root.revealPassword ? "eyeHidden" : "eye"
                                    text: ""
                                    visible: root.daylight
                                    Accessible.name: root.revealPassword
                                                     ? (root.ukrainianLabels ? "Приховати пароль" : qsTr("Hide password"))
                                                     : (root.ukrainianLabels ? "Показати пароль" : qsTr("Show password"))
                                    background: Rectangle {
                                        radius: 12
                                        color: visibilityToggle.hovered ? "#184a41e4" : "transparent"
                                        border.color: visibilityToggle.visualFocus ? "#4a41e4" : "transparent"
                                    }
                                    onClicked: {
                                        root.revealPassword = !root.revealPassword
                                        password.forceActiveFocus()
                                    }
                                }
                            }
                            Label {
                                width: parent.width
                                text: root.resultText
                                visible: text.length > 0
                                color: root.daylight ? "#941e39" : "#ffb79c"
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.AlertMessage
                            }
                        }

                        Row {
                            id: mobileActions
                            width: credentials.columnWidth
                            visible: !root.daylight
                            spacing: 8
                            GlassButton {
                                objectName: "showKeyboard"
                                parent: root.daylight ? desktopKeyboardSlot : mobileActions
                                width: root.daylight ? desktopKeyboardSlot.width : (mobileActions.width - mobileActions.spacing) / 2
                                daylight: root.daylight
                                glyph: "keyboard"
                                text: {
                                    if (!root.showKeys)
                                        return root.ukrainianLabels ? "Клавіатура" : qsTr("Keyboard")
                                    if (root.daylight || root.compact || root.width < 380)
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
                                parent: root.daylight ? desktopSubmitSlot : mobileActions
                                width: root.daylight ? desktopSubmitSlot.width : (mobileActions.width - mobileActions.spacing) / 2
                                daylight: root.daylight
                                text: root.submitting
                                      ? (root.ukrainianLabels ? "Вхід…" : qsTr("Signing in…"))
                                      : (root.ukrainianLabels ? "Увійти" : qsTr("Sign in"))
                                prominent: true
                                enabled: root.canSignIn
                                onClicked: root.signIn()
                            }
                        }
                    }

                    Item {
                        id: desktopSubmitSlot
                        width: parent.width
                        height: 40
                        visible: root.daylight
                    }

                    Item {
                        id: desktopActions
                        width: parent.width
                        height: inlineControls ? 40 : 92
                        visible: root.daylight
                        readonly property bool inlineControls: width >= 320
                        Item {
                            id: desktopSessionSlot
                            width: desktopActions.inlineControls
                                   ? desktopActions.width - desktopKeyboardSlot.width - 12 : desktopActions.width
                            height: 40
                        }
                        Item {
                            id: desktopKeyboardSlot
                            anchors.right: parent.right
                            y: desktopActions.inlineControls ? 0 : 52
                            width: desktopActions.inlineControls ? 128 : desktopActions.width
                            height: 40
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

    GlassButton {
        id: power
        objectName: "powerOptions"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: root.pageMargin
        width: 40
        height: 40
        corner: 20
        daylight: true
        glyph: "power"
        glassTint: "#d8edf8"
        visible: root.daylight && (root.canSuspend || root.canRestart || root.canPowerOff)
        enabled: !root.submitting
        Accessible.name: root.ukrainianLabels ? "Живлення" : qsTr("Power options")
        onClicked: powerMenu.popup(power, 40 - powerMenu.width, -powerMenu.height - 8)

        Menu {
            id: powerMenu
            objectName: "powerMenu"
            width: 176
            padding: 6
            palette.window: "#ece9f8"
            palette.text: "#1c1c2e"
            palette.highlight: "#4a41e4"
            palette.highlightedText: "#ffffff"
            background: DaylightGlass {
                radius: 15
                topTint: "#f3eee8fc"
                bottomTint: "#edc9e6f4"
            }
            MenuItem {
                text: root.ukrainianLabels ? "Призупинити" : qsTr("Suspend")
                height: 40
                enabled: root.canSuspend
                onTriggered: root.displayManager.suspend()
            }
            MenuItem {
                text: root.ukrainianLabels ? "Перезавантажити" : qsTr("Restart")
                height: 40
                enabled: root.canRestart
                onTriggered: root.displayManager.reboot()
            }
            MenuItem {
                text: root.ukrainianLabels ? "Вимкнути" : qsTr("Shut down")
                height: 40
                enabled: root.canPowerOff
                onTriggered: root.displayManager.powerOff()
            }
        }
    }

    Component.onCompleted: updateFocus()
}
