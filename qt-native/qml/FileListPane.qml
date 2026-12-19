import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    property Theme theme: Theme {}
    property string title: ""
    property string subtitle: ""
    property var model
    property int selectedRow: -1
    property bool computerMode: false
    readonly property bool pathEditing: pathField.activeFocus

    signal rowActivated(int row)
    signal rowClicked(int row, int modifiers)
    signal refreshClicked()
    signal upClicked()
    signal selectAllClicked()
    signal newFolderClicked()
    signal openClicked()
    signal browseClicked()
    signal pathEdited(string path)

    radius: theme.radius
    color: theme.surface
    border.color: theme.border
    border.width: 1

    onSubtitleChanged: {
        if (!pathField.activeFocus) {
            pathField.text = root.subtitle
        }
    }

    function sortIndexForKey(key) {
        if (key === "type") {
            return 1
        }
        if (key === "size") {
            return 2
        }
        return 0
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: root.title
                color: theme.text
                font.family: theme.bodyFont
                font.pixelSize: 15
                font.weight: Font.Medium
            }
            Item { Layout.fillWidth: true }
            CompactButton {
                id: computerUp
                objectName: root.computerMode ? "computerUp" : ""
                text: "Up"
                visible: root.computerMode
                enabled: !tiBridge.busy && root.computerMode && root.model && root.model.canGoUp === true
                onClicked: root.upClicked()
            }
            CompactButton {
                id: computerBrowse
                objectName: root.computerMode ? "computerBrowse" : ""
                text: "Browse"
                visible: root.computerMode
                enabled: !tiBridge.busy
                onClicked: root.browseClicked()
            }
            CompactButton {
                id: computerOpen
                objectName: root.computerMode ? "computerOpen" : ""
                text: "Open"
                visible: root.computerMode
                enabled: !tiBridge.busy && root.selectedRow >= 0
                onClicked: root.openClicked()
            }
            CompactButton {
                text: "All"
                visible: !root.computerMode
                enabled: tiBridge.connected && !tiBridge.busy
                onClicked: root.selectAllClicked()
            }
            CompactButton {
                text: "Folder"
                visible: !root.computerMode && tiBridge.supportsFolders
                enabled: tiBridge.connected && !tiBridge.busy
                onClicked: root.newFolderClicked()
            }
            CompactButton {
                text: "Refresh"
                enabled: !tiBridge.busy
                onClicked: root.refreshClicked()
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: "Sort"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 11
            }
            ComboBox {
                id: sortBox
                objectName: root.computerMode ? "computerSort" : "calcSort"
                Layout.preferredWidth: 92
                Layout.preferredHeight: 26
                implicitHeight: 26
                model: ["Name", "Type", "Size"]
                currentIndex: root.sortIndexForKey(root.model ? root.model.sortKey : "name")
                enabled: !tiBridge.busy
                font.pixelSize: 12
                onActivated: function(index) {
                    if (!root.model) {
                        return
                    }
                    root.model.sortKey = index === 1 ? "type" : (index === 2 ? "size" : "name")
                }
                contentItem: Text {
                    leftPadding: 8
                    text: sortBox.displayText
                    color: theme.text
                    font.pixelSize: 12
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                background: Rectangle {
                    radius: 6
                    color: "#1c2230"
                    border.color: theme.border
                    border.width: 1
                }
                popup: Popup {
                    y: sortBox.height
                    width: sortBox.width
                    padding: 4
                    background: Rectangle {
                        color: "#151a23"
                        border.color: theme.border
                        radius: 6
                    }
                    contentItem: ListView {
                        clip: true
                        implicitHeight: contentHeight
                        model: sortBox.popup.visible ? sortBox.delegateModel : null
                        currentIndex: sortBox.highlightedIndex
                    }
                }
                delegate: ItemDelegate {
                    width: sortBox.width
                    highlighted: sortBox.highlightedIndex === index
                    contentItem: Text {
                        text: modelData
                        color: theme.text
                        font.pixelSize: 12
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        color: highlighted ? "#1c2230" : "transparent"
                    }
                }
            }
            CompactButton {
                objectName: root.computerMode ? "computerSortOrder" : "calcSortOrder"
                text: (root.model && root.model.sortDescending) ? "Desc" : "Asc"
                enabled: !tiBridge.busy
                onClicked: {
                    if (root.model) {
                        root.model.sortDescending = !root.model.sortDescending
                    }
                }
            }
            Item { Layout.fillWidth: true }
        }

        TextField {
            id: pathField
            objectName: root.computerMode ? "computerPathField" : ""
            visible: root.computerMode
            Layout.fillWidth: true
            text: root.subtitle
            color: theme.text
            placeholderTextColor: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 11
            selectByMouse: true
            enabled: !tiBridge.busy
            background: Rectangle {
                color: "#1c2230"
                border.color: theme.border
                radius: 6
            }
            onAccepted: root.pathEdited(text)
        }

        Text {
            text: root.subtitle
            color: theme.muted
            font.family: theme.bodyFont
            font.pixelSize: 11
            elide: Text.ElideMiddle
            Layout.fillWidth: true
            visible: !root.computerMode && text.length > 0
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            spacing: 8
            Text {
                text: "Name"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 11
                Layout.fillWidth: true
            }
            Item {
                visible: root.computerMode
                Layout.preferredWidth: 28
            }
            Text {
                objectName: root.computerMode ? "computerTypeHeader" : "calcTypeHeader"
                text: "Type"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 11
                Layout.preferredWidth: 72
            }
            Text {
                text: "Size"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 11
                Layout.preferredWidth: 64
                horizontalAlignment: Text.AlignRight
            }
        }

        Rectangle {
            Layout.fillWidth: true
            height: 1
            color: theme.border
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: root.model
            spacing: 1

            delegate: Item {
                id: del
                width: list.width
                height: 34

                required property int index
                required property string name
                required property string displaySize
                required property string typeLabel
                required property bool isApp
                required property bool isTiFile
                required property bool multiSelected
                property string typeText: typeLabel
                property bool rowSelected: index === root.selectedRow || multiSelected

                Rectangle {
                    anchors.fill: parent
                    radius: 6
                    color: del.rowSelected ? theme.surfaceAlt
                           : (hover.containsMouse ? "#1a2230" : "transparent")
                    border.color: del.rowSelected ? theme.accent : "transparent"
                    border.width: del.rowSelected ? 1 : 0

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 8

                        Text {
                            text: del.name
                            color: theme.text
                            font.family: theme.bodyFont
                            font.pixelSize: 13
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Rectangle {
                            visible: root.computerMode && del.isTiFile
                            radius: 4
                            color: "#2e5bd2c3"
                            implicitHeight: 18
                            implicitWidth: tiLab.implicitWidth + 10
                            Text {
                                id: tiLab
                                anchors.centerIn: parent
                                text: "TI"
                                color: theme.accent
                                font.pixelSize: 10
                                font.bold: true
                            }
                        }

                        Text {
                            objectName: "fileTypeCell"
                            text: del.typeText
                            color: theme.accent
                            font.family: theme.bodyFont
                            font.pixelSize: 11
                            Layout.preferredWidth: 72
                            elide: Text.ElideRight
                        }

                        Text {
                            text: del.displaySize
                            color: theme.muted
                            font.family: theme.bodyFont
                            font.pixelSize: 11
                            Layout.preferredWidth: 64
                            horizontalAlignment: Text.AlignRight
                        }
                    }

                    MouseArea {
                        id: hover
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: function(mouse) { root.rowClicked(del.index, mouse.modifiers) }
                        onDoubleClicked: root.rowActivated(del.index)
                    }
                }
            }

            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                text: "Nothing here yet"
                color: theme.muted
                font.family: theme.bodyFont
                font.pixelSize: 13
            }
        }
    }
}
