import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    objectName: "ceKeypad"
    property var bridge
    property Theme theme: Theme {}
    property bool secondHeld: false
    property bool alphaHeld: false
    property bool alphaLock: false

    implicitWidth: Math.max(pad.implicitWidth, statusRow.implicitWidth)
    implicitHeight: statusRow.implicitHeight + pad.implicitHeight + hint.implicitHeight + 16
    focus: true

    readonly property bool alphaActive: root.alphaHeld || root.alphaLock

    function clearOneShot() {
        root.secondHeld = false
        if (!root.alphaLock) {
            root.alphaHeld = false
        }
    }

    // 0x36 and 0x30 are the physical scan codes, and they are also the
    // cooked GetKey codes for MEM and STAT PLOT. The CE remote-key packet
    // uses cooked codes, so sending those values opened those menus.
    // No published DUSB code presses the physical 2nd or ALPHA key.
    // The dialog keeps the modifier locally and sends the cooked result
    // of the next key. 2nd then ALPHA still sets alpha lock here.
    function pressSecond() {
        root.secondHeld = !root.secondHeld
        if (root.secondHeld) {
            root.alphaHeld = false
        }
    }

    function pressAlpha() {
        if (root.secondHeld) {
            root.alphaLock = true
            root.alphaHeld = true
            root.secondHeld = false
            return
        }
        if (root.alphaLock || root.alphaHeld) {
            root.alphaLock = false
            root.alphaHeld = false
            return
        }
        root.alphaHeld = true
    }

    function sendKey(primary, second, alpha) {
        var key = primary
        if (typeof keyTranslate !== "undefined" && keyTranslate) {
            key = keyTranslate.translate(primary, second, alpha, root.secondHeld, root.alphaActive)
        } else if (root.secondHeld && second) {
            key = second
        } else if (root.alphaActive && alpha) {
            key = alpha
        }
        root.clearOneShot()
        if (key > 0 && root.bridge) {
            root.bridge.sendRemoteKey(key, false)
        }
    }

    function pcAlpha(digit) {
        var letters = [0x99, 0xB2, 0xB3, 0xCC, 0xAD, 0xAE, 0xAF, 0xA8, 0xA9, 0xAA]
        return letters[digit]
    }

    function pcSecond(digit) {
        if (digit === 0) {
            return 0x3E
        }
        if (digit >= 1 && digit <= 9) {
            return 0xF2 + digit
        }
        return 0
    }

    function handlePcKey(event) {
        if (!root.bridge || !root.bridge.connected || root.bridge.busy) {
            return false
        }
        var key = 0
        if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9) {
            var digit = event.key - Qt.Key_0
            key = 0x8E + digit
            if (typeof keyTranslate !== "undefined" && keyTranslate) {
                key = keyTranslate.pcDigit(digit, root.secondHeld, root.alphaActive)
            } else if (root.secondHeld) {
                key = root.pcSecond(digit)
            } else if (root.alphaActive) {
                key = root.pcAlpha(digit)
            }
        } else if (event.key === Qt.Key_Left) {
            key = 0x02
        } else if (event.key === Qt.Key_Right) {
            key = 0x01
        } else if (event.key === Qt.Key_Up) {
            key = 0x03
        } else if (event.key === Qt.Key_Down) {
            key = 0x04
        } else if (event.key === Qt.Key_Backspace) {
            key = (typeof keyTranslate !== "undefined" && keyTranslate)
                  ? keyTranslate.pcBackspace(root.secondHeld)
                  : (root.secondHeld ? 0x0B : 0x0A)
        }
        if (key <= 0) {
            return false
        }
        root.clearOneShot()
        root.bridge.sendRemoteKey(key, event.isAutoRepeat)
        event.accepted = true
        return true
    }

    Keys.onPressed: function(event) { root.handlePcKey(event) }

    component KeyBtn: Rectangle {
        id: keyBtn
        property string primaryLabel: ""
        property string secondLabel: ""
        property string alphaLabel: ""
        property int primary: 0
        property int second: 0
        property int alpha: 0
        property bool modifier: false
        property bool active: false

        Layout.preferredWidth: 96
        Layout.preferredHeight: 54
        clip: true
        radius: 6
        color: !keyBtn.enabledLook ? "#1a2030"
               : (keyMouse.pressed || keyBtn.active ? "#243044"
                  : (keyMouse.containsMouse ? "#222b3c" : "#1c2230"))
        border.color: keyBtn.active ? "#5bd2c3" : (keyBtn.enabledLook ? "#273044" : "#1f2633")
        border.width: 1
        opacity: keyBtn.enabledLook ? 1 : 0.7

        readonly property bool enabledLook: root.bridge && root.bridge.connected && !root.bridge.busy
                                            && (keyBtn.modifier || keyBtn.primary > 0)

        Column {
            anchors.centerIn: parent
            spacing: 0
            width: parent.width - 6

            Text {
                width: parent.width
                text: keyBtn.secondLabel
                color: "#5a8cff"
                font.pixelSize: 9
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                text: keyBtn.primaryLabel
                color: keyBtn.enabledLook ? "#e8edf5" : "#6b7588"
                font.pixelSize: 12
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                text: keyBtn.alphaLabel
                color: "#76eca1"
                font.pixelSize: 9
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
            }
        }

        // 0.1.16 routed the click through clicked(), but only 2nd and ALPHA
        // connected that signal. Other buttons stopped sending a key, so a
        // local 2nd or ALPHA never reached sendKey. Send the cooked result
        // here. Modifier buttons still handle clicked() themselves.
        onClicked: {
            if (!keyBtn.modifier) {
                root.sendKey(keyBtn.primary, keyBtn.second, keyBtn.alpha)
            }
        }

        MouseArea {
            id: keyMouse
            anchors.fill: parent
            hoverEnabled: true
            enabled: keyBtn.enabledLook
            onClicked: keyBtn.clicked()
        }

        signal clicked()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8

        RowLayout {
            id: statusRow
            objectName: "modifierStatus"
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                objectName: "modifierSecond"
                Layout.preferredHeight: 22
                Layout.preferredWidth: secondChip.implicitWidth + 16
                radius: 6
                color: root.secondHeld ? "#243044" : "#1a2030"
                border.color: root.secondHeld ? "#5bd2c3" : "#273044"
                border.width: 1
                Text {
                    id: secondChip
                    anchors.centerIn: parent
                    text: "2nd on"
                    color: root.secondHeld ? "#e8edf5" : "#6b7588"
                    font.pixelSize: 11
                }
            }
            Rectangle {
                objectName: "modifierAlpha"
                Layout.preferredHeight: 22
                Layout.preferredWidth: alphaChip.implicitWidth + 16
                radius: 6
                color: (root.alphaHeld && !root.alphaLock) ? "#243044" : "#1a2030"
                border.color: (root.alphaHeld && !root.alphaLock) ? "#5bd2c3" : "#273044"
                border.width: 1
                Text {
                    id: alphaChip
                    anchors.centerIn: parent
                    text: "alpha on"
                    color: (root.alphaHeld && !root.alphaLock) ? "#e8edf5" : "#6b7588"
                    font.pixelSize: 11
                }
            }
            Rectangle {
                objectName: "modifierAlphaLock"
                Layout.preferredHeight: 22
                Layout.preferredWidth: lockChip.implicitWidth + 16
                radius: 6
                color: root.alphaLock ? "#243044" : "#1a2030"
                border.color: root.alphaLock ? "#5bd2c3" : "#273044"
                border.width: 1
                Text {
                    id: lockChip
                    anchors.centerIn: parent
                    text: "alpha lock"
                    color: root.alphaLock ? "#e8edf5" : "#6b7588"
                    font.pixelSize: 11
                }
            }
            Item { Layout.fillWidth: true }
        }

        GridLayout {
            id: pad
            columns: 5
            rowSpacing: 4
            columnSpacing: 4

            KeyBtn { primaryLabel: "Y="; secondLabel: "stat plot"; alphaLabel: "f1"; primary: 0x49; second: 0x43 }
            KeyBtn { primaryLabel: "WINDOW"; secondLabel: "tblset"; alphaLabel: "f2"; primary: 0x48; second: 0x4B }
            KeyBtn { primaryLabel: "ZOOM"; secondLabel: "format"; alphaLabel: "f3"; primary: 0x2E; second: 0x57 }
            KeyBtn { primaryLabel: "TRACE"; secondLabel: "calc"; alphaLabel: "f4"; primary: 0x5A; second: 0x3B }
            KeyBtn { primaryLabel: "GRAPH"; secondLabel: "table"; alphaLabel: "f5"; primary: 0x44; second: 0x4A }

            KeyBtn {
                objectName: "secondKey"
                primaryLabel: "2nd"
                modifier: true
                active: root.secondHeld
                onClicked: root.pressSecond()
            }
            KeyBtn { primaryLabel: "MODE"; secondLabel: "quit"; primary: 0x45; second: 0x40 }
            KeyBtn { primaryLabel: "↑"; primary: 0x03 }
            KeyBtn { primaryLabel: "DEL"; secondLabel: "ins"; primary: 0x0A; second: 0x0B }
            Item { Layout.preferredWidth: 96; Layout.preferredHeight: 54 }

            KeyBtn {
                objectName: "alphaKey"
                primaryLabel: "ALPHA"
                secondLabel: "A-LOCK"
                modifier: true
                active: root.alphaActive
                onClicked: root.pressAlpha()
            }
            KeyBtn { primaryLabel: "X,T,θ,n"; primary: 0xB4 }
            KeyBtn { primaryLabel: "←"; primary: 0x02 }
            KeyBtn { primaryLabel: "→"; primary: 0x01 }
            KeyBtn { primaryLabel: "STAT"; secondLabel: "list"; primary: 0x31; second: 0x3A }

            Item { Layout.preferredWidth: 96; Layout.preferredHeight: 54 }
            Item { Layout.preferredWidth: 96; Layout.preferredHeight: 54 }
            KeyBtn { primaryLabel: "↓"; primary: 0x04 }
            Item { Layout.preferredWidth: 96; Layout.preferredHeight: 54 }
            Item { Layout.preferredWidth: 96; Layout.preferredHeight: 54 }

            KeyBtn { objectName: "mathKey"; primaryLabel: "MATH"; secondLabel: "test"; alphaLabel: "A"; primary: 0x32; second: 0x33; alpha: 0x9A }
            KeyBtn { primaryLabel: "APPS"; alphaLabel: "B"; primary: 0x2C; alpha: 0x9B }
            KeyBtn { primaryLabel: "PRGM"; secondLabel: "draw"; alphaLabel: "C"; primary: 0x2D; second: 0x2F; alpha: 0x9C }
            KeyBtn { primaryLabel: "VARS"; secondLabel: "distr"; primary: 0x35; second: 0x38 }
            KeyBtn { primaryLabel: "CLEAR"; primary: 0x09 }

            KeyBtn { primaryLabel: "x⁻¹"; secondLabel: "matrix"; alphaLabel: "D"; primary: 0xB6; second: 0x37; alpha: 0x9D }
            KeyBtn { primaryLabel: "SIN"; secondLabel: "sin⁻¹"; alphaLabel: "E"; primary: 0xB7; second: 0xB8; alpha: 0x9E }
            KeyBtn { primaryLabel: "COS"; secondLabel: "cos⁻¹"; alphaLabel: "F"; primary: 0xB9; second: 0xBA; alpha: 0x9F }
            KeyBtn { primaryLabel: "TAN"; secondLabel: "tan⁻¹"; alphaLabel: "G"; primary: 0xBB; second: 0xBC; alpha: 0xA0 }
            KeyBtn { primaryLabel: "^"; secondLabel: "π"; alphaLabel: "H"; primary: 0x84; second: 0xB5; alpha: 0xA1 }

            KeyBtn { primaryLabel: "x²"; secondLabel: "√"; alphaLabel: "I"; primary: 0xBD; second: 0xBE; alpha: 0xA2 }
            KeyBtn { primaryLabel: ","; secondLabel: "EE"; alphaLabel: "J"; primary: 0x8B; second: 0x98; alpha: 0xA3 }
            KeyBtn { primaryLabel: "("; secondLabel: "{"; alphaLabel: "K"; primary: 0x85; second: 0xEC; alpha: 0xA4 }
            KeyBtn { primaryLabel: ")"; secondLabel: "}"; alphaLabel: "L"; primary: 0x86; second: 0xED; alpha: 0xA5 }
            KeyBtn { primaryLabel: "÷"; secondLabel: "e"; alphaLabel: "M"; primary: 0x83; second: 0xEF; alpha: 0xA6 }

            KeyBtn { primaryLabel: "LOG"; secondLabel: "10ˣ"; alphaLabel: "N"; primary: 0xC1; second: 0xC2; alpha: 0xA7 }
            KeyBtn { primaryLabel: "7"; secondLabel: "u"; alphaLabel: "O"; primary: 0x95; second: 0xF9; alpha: 0xA8 }
            KeyBtn { primaryLabel: "8"; secondLabel: "v"; alphaLabel: "P"; primary: 0x96; second: 0xFA; alpha: 0xA9 }
            KeyBtn { primaryLabel: "9"; secondLabel: "w"; alphaLabel: "Q"; primary: 0x97; second: 0xFB; alpha: 0xAA }
            KeyBtn { primaryLabel: "×"; secondLabel: "["; alphaLabel: "R"; primary: 0x82; second: 0x87; alpha: 0xAB }

            KeyBtn { primaryLabel: "LN"; secondLabel: "eˣ"; alphaLabel: "S"; primary: 0xBF; second: 0xC0; alpha: 0xAC }
            KeyBtn { primaryLabel: "4"; secondLabel: "L4"; alphaLabel: "T"; primary: 0x92; second: 0xF6; alpha: 0xAD }
            KeyBtn { primaryLabel: "5"; secondLabel: "L5"; alphaLabel: "U"; primary: 0x93; second: 0xF7; alpha: 0xAE }
            KeyBtn { primaryLabel: "6"; secondLabel: "L6"; alphaLabel: "V"; primary: 0x94; second: 0xF8; alpha: 0xAF }
            KeyBtn { primaryLabel: "−"; secondLabel: "]"; alphaLabel: "W"; primary: 0x81; second: 0x88; alpha: 0xB0 }

            KeyBtn { primaryLabel: "STO▶"; secondLabel: "rcl"; alphaLabel: "X"; primary: 0x8A; second: 0x0C; alpha: 0xB1 }
            KeyBtn { primaryLabel: "1"; secondLabel: "L1"; alphaLabel: "Y"; primary: 0x8F; second: 0xF3; alpha: 0xB2 }
            KeyBtn { primaryLabel: "2"; secondLabel: "L2"; alphaLabel: "Z"; primary: 0x90; second: 0xF4; alpha: 0xB3 }
            KeyBtn { primaryLabel: "3"; secondLabel: "L3"; alphaLabel: "θ"; primary: 0x91; second: 0xF5; alpha: 0xCC }
            KeyBtn { objectName: "plusKey"; primaryLabel: "+"; secondLabel: "mem"; alphaLabel: "\""; primary: 0x80; second: 0x36; alpha: 0xCB }

            KeyBtn { primaryLabel: "ON"; secondLabel: "off" }
            KeyBtn { primaryLabel: "0"; secondLabel: "catalog"; alphaLabel: "space"; primary: 0x8E; second: 0x3E; alpha: 0x99 }
            KeyBtn { primaryLabel: "."; secondLabel: "i"; alphaLabel: ":"; primary: 0x8D; second: 0xEE; alpha: 0xC6 }
            KeyBtn { primaryLabel: "(−)"; secondLabel: "ans"; alphaLabel: "?"; primary: 0x8C; second: 0xC5; alpha: 0xCA }
            KeyBtn { primaryLabel: "ENTER"; secondLabel: "entry"; primary: 0x05; second: 0x0D; alpha: 0x06 }
        }

        Text {
            id: hint
            text: "2nd and ALPHA change the next key sent. 2nd then ALPHA sets alpha lock. Hold-to-repeat keeps one pending key."
            color: root.theme.muted
            font.family: root.theme.bodyFont
            font.pixelSize: 11
            Layout.fillWidth: true
        }
    }
}
