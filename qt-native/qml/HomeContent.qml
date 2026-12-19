import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

/**
 * Brand-forward shell with computer pane + calculator pane and a transfer rail.
 */
Item {
    id: root
    objectName: "homeContent"
    focus: true
    Keys.onPressed: function(event) { root.handlePcKey(event) }
    property var bridge
    property Theme theme: Theme {}
    property int localSelected: -1
    property string localSelectedPath: ""
    property string pendingKind: ""
    property string pendingPath: ""

    function selectedLocalPath() {
        return bridge.localFiles.pathAt(root.localSelected)
    }

    function selectLocalRow(row) {
        root.localSelected = row
        root.localSelectedPath = row >= 0 ? bridge.localFiles.pathAt(row) : ""
    }

    function restoreLocalSelection() {
        if (!root.localSelectedPath) {
            return
        }
        root.localSelected = bridge.localFiles.rowForPath(root.localSelectedPath)
        if (root.localSelected < 0) {
            root.localSelectedPath = ""
        }
    }

    function openConfirm(kind, title, message, path) {
        root.pendingKind = kind
        root.pendingPath = path || ""
        confirmDialog.title = title
        confirmDialog.message = message
        confirmDialog.open()
    }

    function textInputFocused() {
        if (computerPane.pathEditing) {
            return true
        }
        if (folderBrowser.visible || folderDialog.visible) {
            return true
        }
        return false
    }

    function handlePcKey(event) {
        if (!bridge.connected || bridge.busy || root.textInputFocused()) {
            return
        }
        if (confirmDialog.visible || infoDialog.visible || backupListDialog.visible) {
            return
        }
        if (keysPad.handlePcKey(event)) {
            event.accepted = true
            return
        }
    }

    function sendSelected() {
        var path = root.selectedLocalPath()
        if (!path) {
            return
        }
        if (bridge.localPathIsOs(path)) {
            if (!bridge.supportsOsSend) {
                bridge.sendOsPath(path)
                return
            }
            root.openConfirm("os", "Send operating system",
                             "Send " + path + " as the calculator OS? Use only an official TI OS for this model.",
                             path)
            return
        }
        if (bridge.localPathIsBackup(path)) {
            root.openConfirm("restore", "Restore backup",
                             "Restore " + path + " onto the calculator? This writes variables and apps back to the device.",
                             path)
            return
        }
        bridge.sendLocalPath(path)
    }

    function askDelete() {
        var label = bridge.selectedCalcLabel()
        if (!label) {
            return
        }
        root.openConfirm("delete", "Delete from calculator",
                         "Delete " + label + " from the calculator? This cannot be undone.",
                         "")
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#152028" }
            GradientStop { position: 0.5; color: root.theme.bg }
            GradientStop { position: 1.0; color: "#0b0f14" }
        }
    }

    // Soft accent wash
    Rectangle {
        anchors.fill: parent
        opacity: 0.4
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "#285bd2c3" }
            GradientStop { position: 0.4; color: "transparent" }
            GradientStop { position: 1.0; color: "#285a8cff" }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: theme.gap

        ConnectBar {
            theme: root.theme
            bridge: root.bridge
            Layout.fillWidth: true
            opacity: 1
            onDeviceInfoClicked: {
                bridge.refreshDeviceInfo()
                infoDialog.open()
            }
            onBackupClicked: root.openConfirm(
                "backup",
                "Receive backup",
                bridge.backupGuide.length ? bridge.backupGuide : "Receive a backup from the calculator?",
                "")
            onRestoreClicked: {
                var path = root.selectedLocalPath()
                if (!path) {
                    bridge.restoreBackupPath("")
                    return
                }
                root.openConfirm("restore", "Restore backup",
                                 "Restore " + path + " onto the calculator? This writes variables and apps back to the device.",
                                 path)
            }
            onDumpRomClicked: root.openConfirm(
                "rom",
                "Dump ROM",
                "Dump the calculator ROM to calculator_dump.rom? On a TI-84 Plus CE the calculator must be on the home screen so the dump program can run. Do not unplug the cable.",
                "")
            onSendOsClicked: {
                if (!bridge.supportsOsSend) {
                    bridge.sendOsPath(root.selectedLocalPath())
                    return
                }
                var path = root.selectedLocalPath()
                if (!path) {
                    bridge.sendOsPath("")
                    return
                }
                root.openConfirm("os", "Send operating system",
                                 "Send " + path + " as the calculator OS? Use only an official TI OS for this model.",
                                 path)
            }
            onClockClicked: bridge.syncClock()
            onReconnectClicked: bridge.reconnectCalculator()
            onExamClicked: root.openConfirm(
                "exam",
                "Leave exam mode",
                "Take this calculator out of exam mode? On a CE the app sends a temporary file, which is the documented exit path, then deletes that file.",
                "")
            onKeysClicked: {
                keysDialog.open()
                keysPad.forceActiveFocus()
            }
            onReceiveOsClicked: bridge.receiveOs()
            onBackupListClicked: {
                var path = root.selectedLocalPath()
                bridge.listBackupFile(path)
                backupListDialog.listText = bridge.detail
                backupListDialog.open()
            }
        }

        Rectangle {
            visible: bridge.screenStreaming || bridge.hasScreenFrame
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 168 : 0
            radius: theme.radius
            color: theme.surface
            border.color: theme.border
            border.width: 1

            RowLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 12

                Image {
                    id: screenPreview
                    objectName: "screenPreview"
                    Layout.preferredWidth: 192
                    Layout.preferredHeight: 144
                    fillMode: Image.PreserveAspectFit
                    cache: false
                    asynchronous: false
                    source: bridge.hasScreenFrame
                            ? ("image://livescreen/frame/" + bridge.screenFrameId)
                            : ""
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Text {
                        text: bridge.screenStreaming ? "Live screen" : "Last screen frame"
                        color: root.theme.text
                        font.family: root.theme.bodyFont
                        font.pixelSize: 13
                    }
                    Text {
                        text: "Preview waits at least 4 seconds after each frame. A pending key is sent before the next capture."
                        color: root.theme.muted
                        font.family: root.theme.bodyFont
                        font.pixelSize: 11
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 12

            FileListPane {
                id: computerPane
                theme: root.theme
                title: "Computer"
                subtitle: bridge.localFiles.folder
                model: bridge.localFiles
                selectedRow: root.localSelected
                computerMode: true
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                onRowClicked: function(row, modifiers) { root.selectLocalRow(row) }
                onRowActivated: function(row) {
                    root.selectLocalRow(row)
                    var enteredFolder = bridge.localFiles.isDirAt(row)
                    bridge.openLocalFile(row)
                    if (enteredFolder) {
                        root.selectLocalRow(-1)
                    }
                }
                onOpenClicked: bridge.openLocalFile(root.localSelected)
                onRefreshClicked: bridge.localFiles.refresh()
                onUpClicked: {
                    bridge.goUpLocalFolder()
                    root.selectLocalRow(-1)
                }
                onBrowseClicked: {
                    folderBrowser.browsePath = bridge.localFiles.folder
                    folderBrowser.reload()
                    folderBrowser.open()
                }
                onPathEdited: function(path) {
                    if (bridge.setLocalFolder(path)) {
                        root.selectLocalRow(-1)
                    }
                }
            }

            TransferRail {
                theme: root.theme
                bridge: root.bridge
                localSelected: root.localSelected
                calcSelected: bridge.files.selectedRow
                calcSelectedCount: bridge.files.selectedCount
                Layout.fillHeight: true
                onSendClicked: root.sendSelected()
                onReceiveClicked: bridge.receiveSelectedCalcFile()
                onDeleteClicked: root.askDelete()
            }

            FileListPane {
                id: calcPane
                theme: root.theme
                title: "Calculator"
                subtitle: bridge.connected
                          ? (bridge.mockMode ? "Mock device" : bridge.calcName)
                          : "Not connected"
                model: bridge.files
                selectedRow: bridge.files.selectedRow
                computerMode: false
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                onRowClicked: function(row, modifiers) {
                    if (modifiers & Qt.ControlModifier) {
                        bridge.files.toggleRow(row)
                    } else {
                        bridge.files.selectRow(row)
                    }
                }
                onRowActivated: function(row) {
                    bridge.files.selectRow(row)
                    bridge.receiveSelectedCalcFile()
                }
                onRefreshClicked: bridge.refreshDirectory()
                onSelectAllClicked: bridge.files.selectAll()
                onNewFolderClicked: folderDialog.open()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            visible: bridge.lastError.length > 0
            radius: theme.radius
            color: "#3a1c22"
            border.color: theme.danger
            border.width: 1
            implicitHeight: errRow.implicitHeight + 16

            RowLayout {
                id: errRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.margins: 10
                spacing: 10

                Text {
                    text: bridge.lastError
                    color: theme.danger
                    font.family: theme.bodyFont
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                CompactButton {
                    text: "Dismiss"
                    onClicked: bridge.clearError()
                }
            }
        }

        Text {
            objectName: "backendSummary"
            text: bridge.backendSummary
            color: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 11
            Layout.fillWidth: true
            elide: Text.ElideRight
        }
    }

    ThemedDialog {
        id: confirmDialog
        objectName: "confirmDialog"
        property string message: ""
        standardButtons: Dialog.Yes | Dialog.No
        width: Math.min(root.width - 48, 520)
        contentItem: Text {
            text: confirmDialog.message
            wrapMode: Text.WordWrap
            color: root.theme.text
            font.family: root.theme.bodyFont
            font.pixelSize: 13
        }
        onAccepted: {
            if (root.pendingKind === "delete") {
                bridge.deleteSelectedCalcFile()
            } else if (root.pendingKind === "rom") {
                bridge.dumpRom()
            } else if (root.pendingKind === "os") {
                bridge.sendOsPath(root.pendingPath)
            } else if (root.pendingKind === "restore") {
                bridge.restoreBackupPath(root.pendingPath)
            } else if (root.pendingKind === "exam") {
                bridge.leaveExamMode()
            } else if (root.pendingKind === "backup") {
                bridge.receiveBackup()
            }
            root.pendingKind = ""
            root.pendingPath = ""
        }
        onRejected: {
            root.pendingKind = ""
            root.pendingPath = ""
        }
    }

    ThemedDialog {
        id: infoDialog
        objectName: "infoDialog"
        title: "Calculator info"
        standardButtons: Dialog.Close
        width: Math.min(root.width - 48, 520)
        contentItem: Text {
            text: (bridge.deviceInfo.length ? bridge.deviceInfo : "No device info yet.")
                  + (bridge.calcClock !== "—" ? "\nClock: " + bridge.calcClock : "")
            wrapMode: Text.WordWrap
            color: root.theme.text
            font.family: root.theme.bodyFont
            font.pixelSize: 13
        }
    }

    ThemedDialog {
        id: keysDialog
        objectName: "keysDialog"
        title: "Remote keys"
        standardButtons: Dialog.Close
        width: 560
        contentItem: CeKeypad {
            id: keysPad
            bridge: root.bridge
            theme: root.theme
        }
        onOpened: keysPad.forceActiveFocus()
    }

    ThemedDialog {
        id: folderBrowser
        objectName: "folderBrowser"
        title: "Choose folder"
        standardButtons: Dialog.Ok | Dialog.Cancel
        width: Math.min(root.width - 48, 560)
        height: Math.min(root.height - 48, 420)
        property string browsePath: ""
        property var dirs: []

        function reload() {
            folderBrowser.dirs = bridge.localFiles.directoriesAt(folderBrowser.browsePath)
        }

        contentItem: ColumnLayout {
            spacing: 8
            TextField {
                objectName: "folderBrowserPath"
                Layout.fillWidth: true
                text: folderBrowser.browsePath
                color: root.theme.text
                selectByMouse: true
                background: Rectangle {
                    color: "#1c2230"
                    border.color: root.theme.border
                    radius: 6
                }
                onAccepted: {
                    if (bridge.localFiles.isExistingDir(text)) {
                        folderBrowser.browsePath = text
                        folderBrowser.reload()
                    }
                }
            }
            RowLayout {
                CompactButton {
                    text: "Up"
                    enabled: bridge.localFiles.parentOf(folderBrowser.browsePath).length > 0
                    onClicked: {
                        folderBrowser.browsePath = bridge.localFiles.parentOf(folderBrowser.browsePath)
                        folderBrowser.reload()
                    }
                }
                Text {
                    text: "Double-click a folder to enter it. OK lists the current folder."
                    color: root.theme.muted
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
            }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: folderBrowser.dirs
                delegate: Rectangle {
                    width: ListView.view.width
                    height: 28
                    color: browseHover.containsMouse ? "#1c2230" : "transparent"
                    required property string modelData
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 8
                        text: modelData
                        color: root.theme.text
                        font.pixelSize: 12
                        elide: Text.ElideMiddle
                        width: parent.width - 16
                    }
                    MouseArea {
                        id: browseHover
                        anchors.fill: parent
                        hoverEnabled: true
                        onDoubleClicked: {
                            folderBrowser.browsePath = modelData
                            folderBrowser.reload()
                        }
                    }
                }
            }
        }
        onAccepted: {
            if (bridge.setLocalFolder(folderBrowser.browsePath)) {
                root.selectLocalRow(-1)
            }
        }
    }

    ThemedDialog {
        id: folderDialog
        title: "New folder"
        standardButtons: Dialog.Ok | Dialog.Cancel
        property alias folderName: folderField.text
        contentItem: TextField {
            id: folderField
            placeholderText: "Folder name"
            color: root.theme.text
            placeholderTextColor: root.theme.muted
            background: Rectangle {
                color: "#1c2230"
                border.color: root.theme.border
                radius: 6
            }
        }
        onAccepted: bridge.createFolder(folderDialog.folderName)
    }

    ThemedDialog {
        id: backupListDialog
        title: "Backup list"
        standardButtons: Dialog.Close
        property string listText: ""
        width: Math.min(root.width - 48, 520)
        contentItem: Text {
            text: backupListDialog.listText
            wrapMode: Text.WordWrap
            color: root.theme.text
            font.family: root.theme.bodyFont
            font.pixelSize: 13
        }
    }

    Connections {
        target: bridge
        function onTransferFinished(ok, message) {
            if (!ok) {
                return
            }
            // After receive, keep the saved local TI file selected so Send
            // can round-trip it. Send itself still ignores calculator selection.
            if (String(message).indexOf("Received ") === 0
                || String(message).indexOf("Backup saved") === 0
                || String(message).indexOf("ROM dump saved") === 0) {
                root.selectLocalRow(bridge.localFiles.rowForPath(bridge.lastReceivedPath))
            } else {
                root.selectLocalRow(-1)
            }
        }
    }

    Connections {
        target: bridge.localFiles
        function onSortChanged() { root.restoreLocalSelection() }
        function onCountChanged() { root.restoreLocalSelection() }
        function onFolderChanged() { root.selectLocalRow(-1) }
    }
}
