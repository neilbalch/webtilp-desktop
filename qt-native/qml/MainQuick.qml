import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: win
    width: 1280
    height: 1040
    minimumWidth: 980
    minimumHeight: 760
    visible: true
    title: "WebTILP"
    color: "#0d1117"
    palette.window: "#151a23"
    palette.windowText: "#e8edf5"
    palette.base: "#1c2230"
    palette.text: "#e8edf5"
    palette.button: "#1c2230"
    palette.buttonText: "#e8edf5"
    palette.highlight: "#5bd2c3"
    palette.highlightedText: "#0d1117"
    palette.placeholderText: "#98a4bb"

    HomeContent {
        objectName: "homeContent"
        anchors.fill: parent
        bridge: tiBridge
    }
}
