// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtTest
import "../greeter" as Greeter

Item {
    id: view
    width: 540
    height: 1204

    ListModel {
        id: users
        property int lastIndex: 0
        ListElement { name: "test-alex" }
        ListElement { name: "test-kim" }
    }
    ListModel {
        id: sessions
        property int lastIndex: 0
        ListElement { name: "Mainline Shell" }
        ListElement { name: "Phosh" }
    }
    QtObject {
        id: manager
        property bool canSuspend: true
        property bool canReboot: true
        property bool canPowerOff: true
        property int requests: 0
        property string requestedAccount: ""
        property int requestedSession: -1
        property int enteredLength: 0
        property bool rejectImmediately: true

        signal loginFailed()
        signal loginSucceeded()

        function login(account, candidate, session) {
            requests++
            requestedAccount = account
            requestedSession = session
            enteredLength = candidate.length
            if (rejectImmediately) loginFailed()
        }
    }

    Component {
        id: component
        Greeter.Main {
            width: view.width
            height: view.height
            displayManager: manager
            users: view.userFixture
            sessions: view.sessionFixture
        }
    }
    property var userFixture: users
    property var sessionFixture: sessions

    TestCase {
        name: "MainlineGreeter"
        when: windowShown
        property var greeter

        function init() {
            manager.requests = 0
            manager.rejectImmediately = true
            users.lastIndex = 0
            sessions.lastIndex = 0
            greeter = createTemporaryObject(component, view)
            verify(greeter)
        }

        function openSignIn() {
            const button = findChild(greeter, "openSignIn")
            verify(button.visible)
            mouseClick(button)
            tryVerify(() => !greeter.showingCover && findChild(greeter, "password").activeFocus)
        }

        function test_select_account_and_session() {
            openSignIn()
            const account = findChild(greeter, "account")
            const session = findChild(greeter, "session")
            const password = findChild(greeter, "password")
            compare(account.count, 2)
            compare(session.count, 2)
            account.currentIndex = 1
            session.currentIndex = 1
            password.text = "fixture!"
            compare(password.echoMode, TextInput.Password)
            verify(password.displayText !== password.text)
            greeter.signIn()
            compare(manager.requests, 1)
            compare(manager.requestedAccount, "test-kim")
            compare(manager.requestedSession, 1)
            compare(manager.enteredLength, 8)
            compare(password.text, "")
            compare(greeter.submitting, false)
            compare(greeter.resultText, "Sign-in failed")
        }

        function test_manual_account_and_touch_keyboard() {
            openSignIn()
            const field = findChild(greeter, "userName")
            const password = findChild(greeter, "password")
            mouseClick(findChild(greeter, "otherUser"))
            verify(greeter.manualUser)
            greeter.showKeys = true
            verify(!greeter.canSignIn)
            field.text = "  fixture-account  "
            password.forceActiveFocus()
            const keyboard = findChild(greeter, "touchKeyboard")
            keyboard.ukrainian = false
            const key = findChild(keyboard, "key-q")
            verify(key)
            wait(50)
            mouseClick(key)
            compare(password.text, "q")
            keyboard.symbols = true
            const symbol = findChild(keyboard, "key-!")
            verify(symbol)
            wait(50)
            mouseClick(symbol)
            compare(password.text, "q!")
            keyboard.erase()
            compare(password.text, "q")
            greeter.signIn()
            compare(manager.requestedAccount, "fixture-account")
            compare(manager.enteredLength, 1)
            compare(password.text, "")
        }

        function test_landscape_sign_in_and_keyboard_fit() {
            openSignIn()
            const page = findChild(greeter, "scrollPage")
            const signIn = findChild(greeter, "signIn")
            const button = findChild(greeter, "showKeyboard")
            const keyboard = findChild(greeter, "touchKeyboard")
            const password = findChild(greeter, "password")
            greeter.width = 680
            greeter.height = 360
            tryVerify(() => signIn.mapToItem(greeter, 0, signIn.height).y <= greeter.height)
            mouseClick(button)
            tryVerify(() => keyboard.visible && page.contentY > 0)
            verify(password.mapToItem(greeter, 0, 0).y >= page.y)
            verify(signIn.mapToItem(greeter, 0, signIn.height).y <= greeter.height)
            verify(keyboard.mapToItem(greeter, 0, keyboard.height).y <= greeter.height)
        }

        function test_mobile_cover_swipe_and_back_clear_credentials() {
            const cover = findChild(greeter, "lockCover")
            const password = findChild(greeter, "password")
            verify(cover.visible)
            verify(!password.visible)
            verify(!greeter.canSignIn)
            mouseDrag(cover, cover.width / 2, cover.height - 165, 0, -180)
            tryVerify(() => !cover.visible && password.activeFocus)
            password.text = "fixture"
            greeter.showKeys = true
            keyClick(Qt.Key_Escape)
            verify(!greeter.showKeys)
            verify(!cover.visible)
            keyClick(Qt.Key_Escape)
            tryVerify(() => cover.visible)
            compare(password.text, "")
            compare(manager.requests, 0)
        }

        function test_desktop_skips_cover_and_preserves_remembered_session() {
            const password = findChild(greeter, "password")
            greeter.profile = "desktop"
            greeter.width = 1200
            greeter.height = 800
            sessions.lastIndex = 1
            tryVerify(() => password.activeFocus)
            verify(!greeter.showingCover)
            compare(findChild(greeter, "session").currentIndex, 1)
            compare(findChild(greeter, "account").currentIndex, 0)
            users.lastIndex = 20
            compare(findChild(greeter, "account").currentIndex, 0)
        }

        function test_no_listed_accounts_allows_manual_sign_in() {
            greeter.users = null
            mouseClick(findChild(greeter, "openSignIn"))
            const field = findChild(greeter, "userName")
            tryVerify(() => field.activeFocus)
            verify(greeter.manualUser)
            verify(!findChild(greeter, "otherUser").visible)
            verify(!greeter.canSignIn)
            field.text = "fixture-account"
            verify(greeter.canSignIn)
            greeter.sessions = null
            verify(!greeter.canSignIn)
        }

        function test_pending_auth_blocks_duplicate_submissions() {
            openSignIn()
            manager.rejectImmediately = false
            const password = findChild(greeter, "password")
            password.text = "fixture"
            greeter.signIn()
            greeter.signIn()
            compare(manager.requests, 1)
            compare(password.text, "")
            verify(greeter.submitting)
            verify(!greeter.canSignIn)
            manager.loginSucceeded()
            compare(greeter.resultText, "")
            compare(password.text, "")
        }

        function test_pin_pad_types_erases_and_cancels() {
            openSignIn()
            const password = findChild(greeter, "password")
            const side = findChild(greeter, "pinSide")
            compare(side.Accessible.name, "Cancel")
            mouseClick(findChild(greeter, "pin-1"))
            mouseClick(findChild(greeter, "pin-0"))
            compare(password.text, "10")
            compare(password.echoMode, TextInput.Password)
            compare(side.Accessible.name, "Backspace")
            mouseClick(side)
            compare(password.text, "1")
            mouseClick(side)
            compare(password.text, "")
            compare(side.Accessible.name, "Cancel")
            mouseClick(side)
            tryVerify(() => findChild(greeter, "lockCover").visible)
            compare(manager.requests, 0)
        }

        function test_full_keyboard_trades_places_with_the_pad() {
            openSignIn()
            const digit = findChild(greeter, "pin-5")
            const keyboard = findChild(greeter, "touchKeyboard")
            verify(digit.visible && !keyboard.visible)
            mouseClick(findChild(greeter, "showKeyboard"))
            tryVerify(() => keyboard.visible && greeter.showKeys)
            verify(!digit.visible)
            const digits = findChild(greeter, "showDigits")
            verify(digits.visible)
            wait(50)
            mouseClick(digits)
            tryVerify(() => !keyboard.visible && digit.visible)
        }

        function test_power_sheet_and_dark_theme() {
            openSignIn()
            const power = findChild(greeter, "powerOptions")
            const menu = findChild(greeter, "powerMenu")
            verify(power.visible)
            mouseClick(power)
            tryVerify(() => menu.opened)
            keyClick(Qt.Key_Escape)
            tryVerify(() => !menu.visible)
            const title = findChild(greeter, "signInTitle")
            compare(title.color, Qt.color("#1c1c2e"))
            greeter.themeName = "dark"
            compare(title.color, Qt.color("#f4f5f7"))
        }

        function test_indicators_follow_provider_availability() {
            const bluetooth = findChild(greeter, "bluetoothStatus")
            const wifi = findChild(greeter, "wifiStatus")
            const battery = findChild(greeter, "batteryStatus")
            verify(!bluetooth.visible && !wifi.visible && !battery.visible)
            greeter.systemStatus = { bluetooth: "off", batteryPercent: 0 }
            verify(bluetooth.visible && !wifi.visible && battery.visible)
            compare(battery.percent, 0)
            verify(!battery.charging)
            greeter.systemStatus = {
                bluetooth: "connected", wifiConnected: true, wifiStrength: 41,
                batteryPercent: 73, batteryCharging: true
            }
            verify(bluetooth.connected && wifi.visible && battery.charging)
            compare(wifi.strength, 41)
            compare(battery.percent, 73)
            tryVerify(() => bluetooth.mapToItem(greeter, 0, 0).x < wifi.mapToItem(greeter, 0, 0).x)
            verify(wifi.mapToItem(greeter, 0, 0).x < battery.mapToItem(greeter, 0, 0).x)
            greeter.systemStatus = {}
            verify(!bluetooth.visible && !wifi.visible && !battery.visible)
        }
    }
}
