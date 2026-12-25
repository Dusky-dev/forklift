import QtQuick

// One of the user's tags on an app: its name behind its icon or a dot, in its colour.
Rectangle {
    id: root

    property alias text: caption.text
    property alias dotColor: mark.color
    property alias icon: mark.icon
    property real maxWidth: 160

    implicitWidth: Math.min(maxWidth, caption.implicitWidth + 30)
    implicitHeight: 20
    radius: height / 2
    color: Look.surfaceAlt

    TagMark {
        id: mark
        x: 6
        size: 12
        anchors.verticalCenter: root.verticalCenter
    }

    PlainText {
        id: caption
        x: 22
        width: root.width - 30
        anchors.verticalCenter: root.verticalCenter
        font.pixelSize: Look.fontCaption
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
}
