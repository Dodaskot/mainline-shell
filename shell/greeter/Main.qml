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
    // Theme=daylight (Recovery's Daylight) or dark (Graphite); the greeter runs before any user setting.
    property string themeName: typeof config === "undefined" ? "daylight" : (config.stringValue("Theme") || "daylight")
    readonly property bool portraitPhone: width < 600 && width < height
    property bool seenPortraitPhone: false
    onPortraitPhoneChanged: if (portraitPhone) seenPortraitPhone = true
    readonly property bool mobileProfile: profile === "mobile" ||
                                          (profile !== "desktop" && (portraitPhone || seenPortraitPhone))
    onMobileProfileChanged: if (mobileProfile) revealPassword = false
    readonly property bool landscapePhone: mobileProfile && width > height && width >= 560
    Tones { id: tones; dark: root.themeName === "dark" }
    readonly property color ink: tones.ink
    readonly property color muted: tones.muted
    property bool signInOpen: false
    readonly property bool showingCover: mobileProfile && !signInOpen
    onShowingCoverChanged: Qt.callLater(updateFocus)
    readonly property bool ukrainianLabels: Qt.locale().name.startsWith("uk")
    readonly property bool compact: width >= 480 && height < 520
    readonly property int pageMargin: compact ? 12 : 16
    // Fixed logical sizes per height class: a turned phone reflows, nothing is scaled.
    readonly property int keySize: height < 420 ? 48 : height < 760 ? 64 : 76
    property var keyboardField: password
    property bool useSystemStatus: typeof config !== "undefined" && config.boolValue("SystemStatus")
    property var systemStatus: statusProvider.item ? statusProvider.item.snapshot : ({})

    component LoginSelect: ComboBox {
        id: selector
        property bool centered: false
        property string glyph
        height: 44
        font.pixelSize: centered ? (root.mobileProfile ? 17 : 22) : 15
        font.weight: centered ? Font.DemiBold : Font.Normal
        leftPadding: glyph.length ? 42 : 14
        rightPadding: 36
        palette.button: tones.container
        palette.buttonText: tones.ink
        palette.window: tones.dark ? "#191c21" : "#fefdff"
        palette.base: tones.dark ? "#191c21" : "#fefdff"
        palette.text: tones.ink
        palette.windowText: tones.ink
        palette.highlight: tones.accent
        palette.highlightedText: tones.accentInk
        background: Item {
            Rectangle {
                anchors.fill: parent
                anchors.margins: -4
                radius: height / 2
                color: "transparent"
                border.width: 4
                border.color: Qt.rgba(tones.accent.r, tones.accent.g, tones.accent.b, 0.16)
                visible: selector.hovered && selector.enabled
            }
            Surface {
                anchors.fill: parent
                visible: !selector.centered || selector.down || selector.hovered || selector.visualFocus
                radius: height / 2
                elevation: selector.centered ? 0 : 0.6
                shadow: tones.shadow
                fill: selector.centered ? Qt.rgba(tones.accent.r, tones.accent.g, tones.accent.b, 0.12) : tones.container
                edge: selector.centered ? "transparent" : tones.containerEdge
                focusBorder: selector.visualFocus ? tones.accent : "transparent"
            }
        }
        popup.background: Surface {
            radius: 16
            elevation: 1
            shadow: tones.shadow
            fill: tones.dark ? "#191c21" : "#fefdff"
            edge: tones.line
        }
        delegate: ItemDelegate {
            required property var model
            required property int index
            width: selector.width
            height: 44
            text: model[selector.textRole]
            highlighted: selector.highlightedIndex === index
            contentItem: Text {
                text: parent.text
                color: parent.highlighted ? tones.accentInk : tones.ink
                font.pixelSize: 15
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }
            background: Rectangle {
                radius: 12
                anchors.fill: parent
                anchors.margins: 3
                color: parent.highlighted ? tones.accent : "transparent"
            }
        }
        contentItem: Text {
            text: selector.displayText
            color: tones.ink
            font: selector.font
            horizontalAlignment: selector.centered ? Text.AlignHCenter : Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        indicator: SignInIcon {
            x: selector.width - width - 14
            y: (selector.height - height) / 2
            width: 20
            height: 20
            glyph: "chevron"
            ink: tones.accent
        }
        SignInIcon {
            x: 13
            anchors.verticalCenter: selector.verticalCenter
            visible: selector.glyph.length > 0
            glyph: selector.glyph
            ink: tones.accent
        }
    }

    component LoginField: TextField {
        id: field
        property bool large: false
        height: large ? 60 : 44
        color: tones.ink
        placeholderTextColor: tones.muted
        selectionColor: tones.accent
        selectedTextColor: tones.accentInk
        font.pixelSize: large && echoMode === TextInput.Password && text.length ? 26 : 15
        background: Item {
            // Recovery's password field: a soft tint in place of an outlined box.
            Rectangle {
                anchors.fill: parent
                visible: field.large
                radius: 26
                color: Qt.rgba(tones.tint.r, tones.tint.g, tones.tint.b, tones.dark ? 0.12 : 0.34)
                border.width: field.activeFocus ? 2 : 0
                border.color: Qt.rgba(tones.accent.r, tones.accent.g, tones.accent.b, 0.55)
            }
            Surface {
                anchors.fill: parent
                visible: !field.large
                radius: 14
                elevation: 0
                fill: tones.field
                edge: tones.line
                focusBorder: field.activeFocus ? tones.accent : "transparent"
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

    function typeDigit(value) {
        if (submitting) return
        password.insert(password.cursorPosition, value)
        password.forceActiveFocus()
    }

    function eraseDigit() {
        if (submitting) return
        if (password.selectionStart < password.selectionEnd)
            password.remove(password.selectionStart, password.selectionEnd)
        else if (password.cursorPosition > 0)
            password.remove(password.cursorPosition - 1, password.cursorPosition)
        password.forceActiveFocus()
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

    Backdrop {
        anchors.fill: parent
        dark: tones.dark
    }
    StatusRow {
        id: statusRow
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        now: root.now
        showClock: root.mobileProfile && !root.showingCover
        showIdentity: root.mobileProfile
        ukrainianLabels: root.ukrainianLabels
        hardware: root.systemStatus
        foreground: tones.ink
        accent: tones.accent
    }

    LockCover {
        id: cover
        objectName: "lockCover"
        anchors { top: statusRow.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        now: root.now
        tones: tones
        ukrainianLabels: root.ukrainianLabels
        visible: root.showingCover
        onSignInRequested: root.signInOpen = true
    }

    // The phone's header, as on Recovery's password page: back to the clock, power at the side.
    Item {
        id: phoneHeader
        anchors.top: statusRow.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.mobileProfile ? (root.height < 420 ? 44 : 56) : 0
        visible: root.mobileProfile && !root.showingCover
        LoginButton {
            objectName: "backToClock"
            x: 14
            anchors.verticalCenter: parent.verticalCenter
            width: 44
            height: 44
            tones: tones
            enabled: !root.submitting
            glyph: "back"
            text: ""
            Accessible.name: root.ukrainianLabels ? "Назад до годинника" : qsTr("Back to clock")
            onClicked: root.closeSignIn()
        }
    }

    Flickable {
        id: page
        objectName: "scrollPage"
        anchors.top: root.mobileProfile ? phoneHeader.bottom : (root.useSystemStatus ? statusRow.bottom : parent.top)
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: !root.mobileProfile && power.visible && root.width < 600 && root.height < 520 ? 56 : 0
        contentWidth: width
        contentHeight: Math.max(height, stack.height + 2 * root.pageMargin)
        clip: true
        visible: !root.showingCover
        boundsBehavior: Flickable.StopAtBounds
        onHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        onContentHeightChanged: if (root.showKeys) bringKeysIntoView.restart()
        function revealFocus(item) {
            if (root.showKeys || !item)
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

        // The phone turned sideways: the form on the left, the pad or keyboard on the right.
        Row {
            id: stack
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(root.mobileProfile ? 4 : root.pageMargin,
                        (page.height - height) / 2 - (desktopTime.visible ? Math.min(42, (page.height - height) * 0.1) : 0))
            spacing: root.landscapePhone ? 40 : 0

            Column {
                id: formColumn
                width: root.landscapePhone ? Math.min(420, (page.width - 32 - stack.spacing) / 2)
                                           : Math.max(0, Math.min(page.width - 32, root.mobileProfile ? 420 : 520))
                spacing: root.mobileProfile ? (root.height < 420 ? 8 : 14) : 18

                Column {
                    id: desktopTime
                    width: parent.width
                    visible: !root.mobileProfile && page.height >= 440 && !root.showKeys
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

                Item {
                    id: card
                    objectName: "loginCard"
                    readonly property int formInset: !root.mobileProfile && width >= 416 ? 24 : (root.mobileProfile ? 0 : 16)
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: root.mobileProfile ? parent.width : Math.min(448, parent.width)
                    height: form.height + (root.mobileProfile ? 0 : 2 * root.pageMargin + 8)

                    // On the PC a Recovery tile carries the form; the phone's page needs none.
                    Surface {
                        anchors.fill: parent
                        visible: !root.mobileProfile
                        radius: 26
                        elevation: 2
                        shadow: tones.shadow
                        fill: tones.panel
                        edge: tones.dark ? tones.line : "#e6ffffff"
                    }

                    Column {
                        id: form
                        x: card.formInset
                        y: root.mobileProfile ? 0 : root.pageMargin + 4
                        width: card.width - 2 * card.formInset
                        spacing: root.mobileProfile ? (root.height < 420 ? 6 : 10) : 12

                        Label {
                            objectName: "signInTitle"
                            width: parent.width
                            visible: root.mobileProfile
                            horizontalAlignment: Text.AlignHCenter
                            text: root.ukrainianLabels ? "Введіть пароль" : qsTr("Enter password")
                            color: root.ink
                            font.pixelSize: root.height < 420 ? 20 : 26
                            font.weight: Font.Bold
                            wrapMode: Text.Wrap
                        }

                        Item {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 76
                            height: 76
                            visible: !root.mobileProfile && page.height >= 440 && !root.compact
                            Rectangle {
                                anchors.fill: parent
                                radius: width / 2
                                color: tones.iconTile
                                border.width: 1
                                border.color: tones.dark ? tones.line : "#ffffff"
                            }
                            SignInIcon {
                                anchors.centerIn: parent
                                width: 40
                                height: 40
                                glyph: "account"
                                ink: tones.accent
                            }
                        }

                        Column {
                            id: accountColumn
                            width: parent.width
                            spacing: root.mobileProfile ? 4 : 8
                            LoginSelect {
                                id: account
                                objectName: "account"
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: root.mobileProfile ? Math.min(parent.width, Math.max(160, implicitContentWidth + 84))
                                                          : parent.width
                                visible: !root.manualUser
                                enabled: !root.submitting
                                model: root.users
                                textRole: "name"
                                valueRole: "name"
                                currentIndex: root.savedIndex(root.users, count)
                                centered: true
                                glyph: root.mobileProfile ? "account" : ""
                                Accessible.name: root.ukrainianLabels ? "Користувач" : qsTr("User")
                                onActivated: { root.clearPassword(); root.resultText = "" }
                            }
                            LoginField {
                                id: userName
                                objectName: "userName"
                                width: parent.width
                                visible: root.manualUser
                                enabled: !root.submitting
                                horizontalAlignment: root.mobileProfile ? TextInput.AlignHCenter : TextInput.AlignLeft
                                placeholderText: root.ukrainianLabels ? "Ім’я користувача" : qsTr("User name")
                                Accessible.name: placeholderText
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                onActiveFocusChanged: if (activeFocus) root.keyboardField = userName
                                onAccepted: password.forceActiveFocus()
                            }
                            LoginButton {
                                objectName: "otherUser"
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: Math.min(parent.width, implicitWidth + 24)
                                height: root.mobileProfile ? 34 : 38
                                tones: tones
                                flat: true
                                font.pixelSize: 14
                                text: root.manualUser
                                      ? (root.ukrainianLabels ? "Список користувачів" : qsTr("Account list"))
                                      : (root.ukrainianLabels ? "Інший користувач" : qsTr("Other user"))
                                visible: account.count > 0
                                enabled: !root.submitting
                                onClicked: {
                                    root.preferManualUser = !root.manualUser
                                    root.resultText = ""
                                    root.clearPassword()
                                    root.updateFocus()
                                }
                            }
                        }

                        LoginField {
                            id: password
                            objectName: "password"
                            width: parent.width
                            large: root.mobileProfile
                            enabled: !root.submitting
                            horizontalAlignment: root.mobileProfile ? TextInput.AlignHCenter : TextInput.AlignLeft
                            leftPadding: root.mobileProfile ? 16 : 42
                            rightPadding: root.mobileProfile ? 16 : 48
                            echoMode: !root.mobileProfile && root.revealPassword ? TextInput.Normal : TextInput.Password
                            passwordCharacter: "●"
                            passwordMaskDelay: 0
                            placeholderText: root.ukrainianLabels ? "Пароль" : qsTr("Password")
                            Accessible.name: placeholderText
                            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                            onActiveFocusChanged: if (activeFocus) root.keyboardField = password
                            onAccepted: root.signIn()

                            SignInIcon {
                                x: 13
                                anchors.verticalCenter: password.verticalCenter
                                visible: !root.mobileProfile
                                glyph: "lock"
                                ink: tones.accent
                            }
                            LoginButton {
                                id: visibilityToggle
                                objectName: "revealPassword"
                                anchors.right: parent.right
                                anchors.rightMargin: 2
                                anchors.verticalCenter: parent.verticalCenter
                                width: 40
                                height: 40
                                tones: tones
                                flat: true
                                glyph: root.revealPassword ? "eyeHidden" : "eye"
                                text: ""
                                visible: !root.mobileProfile
                                Accessible.name: root.revealPassword
                                                 ? (root.ukrainianLabels ? "Приховати пароль" : qsTr("Hide password"))
                                                 : (root.ukrainianLabels ? "Показати пароль" : qsTr("Show password"))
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
                            horizontalAlignment: root.mobileProfile ? Text.AlignHCenter : Text.AlignLeft
                            color: tones.danger
                            wrapMode: Text.Wrap
                            Accessible.role: Accessible.AlertMessage
                            Accessible.name: text
                        }

                        Item {
                            id: portraitKeysSlot
                            width: parent.width
                            height: root.mobileProfile && !root.landscapePhone ? keysArea.height : 0
                            visible: height > 0
                        }

                        LoginSelect {
                            id: session
                            objectName: "session"
                            parent: root.mobileProfile ? form : desktopSessionSlot
                            width: root.mobileProfile ? form.width : desktopSessionSlot.width
                            enabled: !root.submitting
                            model: root.sessions
                            textRole: "name"
                            currentIndex: root.savedIndex(root.sessions, count)
                            Accessible.name: root.ukrainianLabels ? "Сеанс" : qsTr("Session")
                            glyph: "session"
                            onActivated: { root.clearPassword(); root.resultText = "" }
                        }

                        Row {
                            id: submitRow
                            width: parent.width
                            spacing: 8
                            LoginButton {
                                objectName: "showDigits"
                                width: 84
                                height: root.mobileProfile ? 50 : 44
                                tones: tones
                                visible: root.mobileProfile && root.showKeys
                                text: "123"
                                Accessible.name: root.ukrainianLabels ? "Цифри" : qsTr("Digits")
                                onClicked: { root.showKeys = false; password.forceActiveFocus() }
                            }
                            LoginButton {
                                objectName: "signIn"
                                width: parent.width - (root.mobileProfile && root.showKeys ? 84 + submitRow.spacing : 0)
                                height: root.mobileProfile ? 50 : 44
                                tones: tones
                                text: root.submitting
                                      ? (root.ukrainianLabels ? "Вхід…" : qsTr("Signing in…"))
                                      : (root.ukrainianLabels ? "Увійти" : qsTr("Sign in"))
                                prominent: password.text.length > 0 || root.submitting
                                enabled: root.canSignIn
                                onClicked: root.signIn()
                            }
                        }

                        Item {
                            id: desktopActions
                            width: parent.width
                            height: inlineControls ? 44 : 100
                            visible: !root.mobileProfile
                            readonly property bool inlineControls: width >= 320
                            Item {
                                id: desktopSessionSlot
                                width: desktopActions.inlineControls
                                       ? desktopActions.width - desktopKeyboard.width - 12 : desktopActions.width
                                height: 44
                            }
                            LoginButton {
                                id: desktopKeyboard
                                objectName: root.mobileProfile ? "" : "showKeyboard"
                                anchors.right: parent.right
                                y: desktopActions.inlineControls ? 0 : 56
                                width: desktopActions.inlineControls ? 136 : desktopActions.width
                                height: 44
                                tones: tones
                                glyph: "keyboard"
                                text: root.showKeys ? (root.ukrainianLabels ? "Сховати" : qsTr("Hide"))
                                                    : (root.ukrainianLabels ? "Клавіатура" : qsTr("Keyboard"))
                                Accessible.name: root.showKeys
                                                 ? (root.ukrainianLabels ? "Сховати клавіатуру" : qsTr("Hide keyboard"))
                                                 : (root.ukrainianLabels ? "Клавіатура" : qsTr("Keyboard"))
                                enabled: !root.submitting
                                onClicked: {
                                    root.showKeys = !root.showKeys
                                    if (root.showKeys) root.keyboardField.forceActiveFocus()
                                }
                            }
                        }
                    }
                }

                TouchKeyboard {
                    id: touchKeys
                    objectName: "touchKeyboard"
                    parent: root.mobileProfile ? keysArea : formColumn
                    width: root.mobileProfile ? keysArea.width : formColumn.width
                    visible: root.showKeys
                    enabled: !root.submitting
                    field: root.keyboardField
                    tones: tones
                    ukrainianLabels: root.ukrainianLabels
                    keyHeight: root.compact || root.height < 420 ? 39 : 46
                }
            }

            // The phone's pad or keyboard: under the field upright, beside the form when turned.
            Item {
                id: keysArea
                parent: root.landscapePhone ? stack : portraitKeysSlot
                visible: root.mobileProfile
                width: root.landscapePhone ? Math.min(460, (page.width - 32 - stack.spacing) / 2) : portraitKeysSlot.width
                height: root.showKeys ? touchKeys.height : pinPad.height
                PinPad {
                    id: pinPad
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: root.mobileProfile && !root.showKeys
                    enabled: !root.submitting
                    tones: tones
                    keySize: root.keySize
                    typed: password.text.length > 0
                    ukrainianLabels: root.ukrainianLabels
                    keyboardObjectName: root.mobileProfile ? "showKeyboard" : ""
                    onDigit: value => root.typeDigit(value)
                    onErase: root.eraseDigit()
                    onCancel: root.closeSignIn()
                    onKeyboard: {
                        root.showKeys = true
                        root.keyboardField.forceActiveFocus()
                    }
                }
            }
        }
        Timer {
            id: bringKeysIntoView
            interval: 0
            onTriggered: page.contentY = Math.max(0, page.contentHeight - page.height)
        }
    }

    LoginButton {
        id: power
        objectName: "powerOptions"
        anchors.right: parent.right
        anchors.rightMargin: root.mobileProfile ? 14 : root.pageMargin
        y: root.mobileProfile ? phoneHeader.y + (phoneHeader.height - height) / 2
                              : parent.height - height - root.pageMargin
        width: 44
        height: 44
        tones: tones
        glyph: "power"
        text: ""
        visible: !root.showingCover && (root.canSuspend || root.canRestart || root.canPowerOff)
        enabled: !root.submitting
        Accessible.name: root.ukrainianLabels ? "Живлення" : qsTr("Power options")
        onClicked: powerMenu.open()
    }

    // Recovery's power sheet: one tile per action over a veiled page, closed by a tap outside.
    Popup {
        id: powerMenu
        objectName: "powerMenu"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(360, root.width - 48)
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Overlay.modal: Rectangle { color: tones.dark ? "#e00b0d10" : "#e6efedfa" }
        background: Item { }
        contentItem: Column {
            spacing: 12
            Repeater {
                model: [
                    { glyph: "power", tile: tones.dark ? "#4a2328" : "#ffd6d9", ink: tones.dark ? "#ffadb3" : "#c81f40",
                      label: root.ukrainianLabels ? "Вимкнути" : qsTr("Shut down"), action: "powerOff", allowed: root.canPowerOff },
                    { glyph: "restart", tile: tones.dark ? "#23436c" : "#cde7ff", ink: tones.dark ? "#a6d1ff" : "#085dc7",
                      label: root.ukrainianLabels ? "Перезавантажити" : qsTr("Restart"), action: "reboot", allowed: root.canRestart },
                    { glyph: "suspend", tile: tones.dark ? "#4e3468" : "#eedbff", ink: tones.dark ? "#dbb8ff" : "#7a31ca",
                      label: root.ukrainianLabels ? "Призупинити" : qsTr("Suspend"), action: "suspend", allowed: root.canSuspend }
                ]
                delegate: AbstractButton {
                    id: powerItem
                    required property var modelData
                    width: powerMenu.width
                    height: 64
                    visible: modelData.allowed
                    text: modelData.label
                    Accessible.role: Accessible.MenuItem
                    Accessible.name: text
                    focusPolicy: Qt.StrongFocus
                    onClicked: {
                        powerMenu.close()
                        root.displayManager[modelData.action]()
                    }
                    Keys.onReturnPressed: clicked()
                    background: Item {
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: -4
                            radius: 24
                            color: "transparent"
                            border.width: 4
                            border.color: Qt.rgba(tones.accent.r, tones.accent.g, tones.accent.b, 0.16)
                            visible: powerItem.hovered
                        }
                        Surface {
                            anchors.fill: parent
                            radius: 20
                            elevation: 1.2
                            shadow: tones.shadow
                            fill: powerItem.down ? tones.container : (tones.dark ? "#191c21" : "#fefdff")
                            edge: tones.dark ? tones.line : "#ffffff"
                            focusBorder: powerItem.visualFocus ? tones.accent : "transparent"
                        }
                    }
                    contentItem: Row {
                        leftPadding: 14
                        spacing: 16
                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 40
                            height: 40
                            radius: 13
                            color: powerItem.modelData.tile
                            SignInIcon {
                                anchors.centerIn: parent
                                glyph: powerItem.modelData.glyph
                                ink: powerItem.modelData.ink
                            }
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: powerItem.text
                            color: tones.ink
                            font.pixelSize: 17
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }
            Text {
                width: powerMenu.width
                horizontalAlignment: Text.AlignHCenter
                text: root.ukrainianLabels ? "Торкніться поза меню, щоб закрити" : qsTr("Touch outside the menu to close it")
                color: tones.muted
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }
    }

    Component.onCompleted: updateFocus()
}
