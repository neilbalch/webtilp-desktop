import QtQuick
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: win
    width: 1280
    height: 1040
    minimumWidth: 980
    minimumHeight: 760
    title: "WebTILP"

    pageStack.initialPage: Kirigami.Page {
        title: ""
        padding: 0

        HomeContent {
            objectName: "homeContent"
            anchors.fill: parent
            bridge: tiBridge
        }
    }
}
