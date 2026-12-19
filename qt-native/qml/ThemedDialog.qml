import QtQuick
import QtQuick.Controls

Dialog {
    id: root
    modal: true
    anchors.centerIn: parent
    padding: 16

    background: Rectangle {
        color: "#151a23"
        border.color: "#273044"
        border.width: 1
        radius: 10
    }

    header: Rectangle {
        implicitHeight: titleLabel.implicitHeight + 20
        color: "#1c2230"
        radius: 10

        // Cover the bottom radius so the header sits flush against the body.
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 10
            color: "#1c2230"
        }

        Text {
            id: titleLabel
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            text: root.title
            color: "#e8edf5"
            font.pixelSize: 14
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
    }

    Overlay.modal: Rectangle {
        color: "#99000000"
    }
}
