pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

ListView {
    id: root

    visible: count > 0
    height: 280
    orientation: ListView.Horizontal
    spacing: 14
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    delegate: Card {
        id: frame

        required property string modelData

        // a README shows buttons and other small things too
        readonly property bool useless: shot.status === Image.Error
            || (shot.status === Image.Ready && (shot.implicitWidth < 200 || shot.implicitHeight < 150))

        visible: !useless
        height: root.height
        width: useless ? 0 : shot.status === Image.Ready ? Math.min(560, shot.implicitWidth * height / Math.max(1, shot.implicitHeight)) : 440

        Image {
            id: shot
            anchors.fill: frame
            anchors.margins: 1
            source: frame.modelData
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            sourceSize.height: 560
        }

        BusyIndicator {
            anchors.centerIn: frame
            running: shot.status === Image.Loading
            visible: running
        }
    }
}
