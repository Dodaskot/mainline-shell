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
        property int requests: 0
        property string requestedAccount: ""
        property int requestedSession: -1
        property int enteredLength: 0

        signal loginFailed()
        signal loginSucceeded()

        function login(account, candidate, session) {
            requests++
            requestedAccount = account
            requestedSession = session
            enteredLength = candidate.length
            loginFailed()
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
            greeter = createTemporaryObject(component, view)
            verify(greeter)
        }

        function test_select_account_and_session() {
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
            const field = findChild(greeter, "userName")
            const password = findChild(greeter, "password")
            greeter.manualUser = true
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
    }
}
