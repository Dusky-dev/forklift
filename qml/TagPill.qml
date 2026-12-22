import QtQuick

// One of the user's tags on an app: its name behind a dot in its colour.
Rectangle {
    id: root

    property alias text: caption.text
    property alias dotColor: dot.color
    property real maxWidth: 160

    implicitWidth: Math.min(maxWidth, caption.implicitWidth + 28)
    implicitHeight: 20
    radius: height / 2
    color: Look.surfaceAlt

    Rectangle {
        id: dot
        x: 8
        width: 8
        height: 8
        radius: 4
        anchors.verticalCenter: root.verticalCenter
    }

    PlainText {
        id: caption
        x: 20
        width: root.width - 28
        anchors.verticalCenter: root.verticalCenter
        font.pixelSize: Look.fontCaption
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
}
