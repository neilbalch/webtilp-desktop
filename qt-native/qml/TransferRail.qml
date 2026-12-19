import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    property Theme theme: Theme {}
    property var bridge
    property int localSelected: -1
    property int calcSelected: -1
    property int calcSelectedCount: 0

    signal sendClicked()
    signal receiveClicked()
    signal deleteClicked()

    implicitWidth: 132

    ColumnLayout {
        anchors.centerIn: parent
        spacing: 12
        width: parent.width - 8

        Text {
            text: "Transfer"
            color: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 11
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
        }

        CompactButton {
            id: sendButton
            objectName: "sendButton"
            Layout.fillWidth: true
            text: "Send →"
            // Send needs a local TI file while connected. Calculator-side
            // selection is only for Receive.
            enabled: bridge.connected && !bridge.busy && root.localSelected >= 0
                     && bridge.localFiles.count > 0
                     && bridge.localFiles.isTiFileAt(root.localSelected)
            onClicked: root.sendClicked()
        }

        CompactButton {
            Layout.fillWidth: true
            text: "← Receive"
            enabled: bridge.connected && !bridge.busy && (root.calcSelectedCount > 0 || root.calcSelected >= 0)
            onClicked: root.receiveClicked()
        }

        CompactButton {
            id: deleteButton
            objectName: "deleteButton"
            Layout.fillWidth: true
            text: "Delete"
            enabled: bridge.connected && !bridge.busy && (root.calcSelectedCount > 0 || root.calcSelected >= 0)
            onClicked: root.deleteClicked()
        }

        CompactButton {
            Layout.fillWidth: true
            text: "Cancel"
            enabled: bridge.busy
            onClicked: bridge.cancelTransfer()
        }

        ProgressBar {
            Layout.fillWidth: true
            from: 0
            to: 1
            value: bridge.progress
            visible: bridge.busy || bridge.progress > 0
        }

        Text {
            text: bridge.progressText
            color: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 11
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            Layout.fillWidth: true
            visible: text.length > 0
        }
    }
}
