import QtQuick
import QtQuick.Controls

Button {
    id: root
    property bool active: false

    font.pixelSize: 12
    font.family: "\"Avenir Next\", Cantarell, \"Noto Sans\", sans-serif"
    padding: 4
    leftPadding: 8
    rightPadding: 8
    topPadding: 3
    bottomPadding: 3
    implicitHeight: 26
    implicitWidth: Math.max(44, contentItem.implicitWidth + leftPadding + rightPadding)

    contentItem: Text {
        text: root.text
        font: root.font
        color: root.enabled ? "#e8edf5" : "#6b7588"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        implicitHeight: 26
        radius: 6
        color: !root.enabled ? "#1a2030"
               : (root.down || root.active ? "#243044"
                  : (root.hovered ? "#222b3c" : "#1c2230"))
        border.color: root.active ? "#5bd2c3"
                      : (root.enabled ? "#273044" : "#1f2633")
        border.width: 1
    }
}
