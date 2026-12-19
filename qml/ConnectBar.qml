import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    property Theme theme: Theme {}
    property var bridge

    signal deviceInfoClicked()
    signal backupClicked()
    signal restoreClicked()
    signal dumpRomClicked()
    signal sendOsClicked()
    signal clockClicked()
    signal reconnectClicked()
    signal examClicked()
    signal keysClicked()
    signal receiveOsClicked()
    signal backupListClicked()

    radius: theme.radius
    color: theme.surface
    border.color: theme.border
    border.width: 1
    implicitHeight: col.implicitHeight + 24

    component ActionGroup: Rectangle {
        id: group
        property string title: ""
        default property alias buttons: buttonRow.data
        color: root.theme.surfaceAlt
        border.color: root.theme.border
        border.width: 1
        radius: 8
        implicitWidth: groupCol.implicitWidth + 16
        implicitHeight: groupCol.implicitHeight + 12

        Column {
            id: groupCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 8
            spacing: 6

            Text {
                text: group.title
                color: root.theme.muted
                font.family: root.theme.bodyFont
                font.pixelSize: 10
                font.letterSpacing: 0.6
            }

            Row {
                id: buttonRow
                spacing: 6
            }
        }
    }

    ColumnLayout {
        id: col
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 12
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                width: 10
                height: 10
                radius: 5
                color: bridge.connected
                       ? (bridge.mockMode ? theme.accent2 : theme.accent)
                       : theme.danger
            }

            Text {
                text: bridge.status + "  ·  " + bridge.calcName + "  ·  OS " + bridge.osVersion
                      + (bridge.calcClock !== "—" ? "  ·  " + bridge.calcClock : "")
                color: theme.text
                font.family: theme.bodyFont
                font.pixelSize: 14
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: bridge.usbAvailable ? "USB seen" : "No USB"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 12
            }
        }

        Text {
            text: bridge.detail
            color: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 12
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Flow {
            Layout.fillWidth: true
            spacing: 8

            ActionGroup {
                objectName: "groupConnection"
                title: "CONNECTION"

                CompactButton {
                    text: bridge.connected ? "Disconnect" : "Connect"
                    enabled: !bridge.busy
                    onClicked: bridge.connected ? bridge.disconnectCalculator()
                                                : bridge.connectCalculator()
                }
                CompactButton {
                    text: "Probe USB"
                    enabled: !bridge.busy
                    onClicked: bridge.refreshUsb()
                }
                CompactButton {
                    text: "Mock"
                    enabled: !bridge.busy
                    onClicked: bridge.enableMockPreview()
                }
                CompactButton {
                    id: reconnectButton
                    objectName: "reconnectButton"
                    text: "Reconnect"
                    enabled: !bridge.busy && (bridge.connected || bridge.needsReconnect || bridge.usbAvailable)
                    onClicked: root.reconnectClicked()
                }
            }

            ActionGroup {
                objectName: "groupScreen"
                title: "SCREEN"

                CompactButton {
                    text: "Screenshot"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: bridge.takeScreenshot()
                }
                CompactButton {
                    id: keysButton
                    objectName: "keysButton"
                    text: "Keys"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.keysClicked()
                }
                CompactButton {
                    id: streamButton
                    objectName: "streamButton"
                    text: bridge.screenStreaming ? "Stop stream" : "Stream"
                    enabled: bridge.screenStreaming || (bridge.connected && !bridge.busy)
                    onClicked: bridge.screenStreaming ? bridge.stopScreenStream()
                                                      : bridge.startScreenStream()
                }
            }

            ActionGroup {
                objectName: "groupDevice"
                title: "DEVICE"

                CompactButton {
                    text: "Device info"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.deviceInfoClicked()
                }
                CompactButton {
                    text: "Sync clock"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.clockClicked()
                }
                CompactButton {
                    text: "Leave exam"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.examClicked()
                }
            }

            ActionGroup {
                objectName: "groupStorage"
                title: "STORAGE"

                CompactButton {
                    id: backupButton
                    objectName: "backupButton"
                    text: "Backup"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.backupClicked()
                }
                CompactButton {
                    text: "Restore"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.restoreClicked()
                }
                CompactButton {
                    text: "Dump ROM"
                    enabled: bridge.connected && !bridge.busy
                    onClicked: root.dumpRomClicked()
                }
                CompactButton {
                    text: "Backup list"
                    enabled: !bridge.busy
                    onClicked: root.backupListClicked()
                }
                CompactButton {
                    id: sendOsButton
                    objectName: "sendOsButton"
                    text: "Send OS"
                    enabled: bridge.connected && !bridge.busy && bridge.supportsOsSend
                    onClicked: root.sendOsClicked()
                }
                CompactButton {
                    id: receiveOsButton
                    objectName: "receiveOsButton"
                    text: "Receive OS"
                    enabled: bridge.connected && !bridge.busy && bridge.supportsOsReceive
                    onClicked: root.receiveOsClicked()
                }
            }
        }
    }
}
