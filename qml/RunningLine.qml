import QtQuick
import QtQuick.Controls.Basic

// Something is being done, for which nobody knows how long it takes
ProgressBar {
    id: root

    indeterminate: true
    implicitHeight: 6

    background: Rectangle {
        radius: height / 2
        color: Look.surfaceAlt
    }

    contentItem: Item {
        clip: true

        Rectangle {
            width: root.width * 0.3
            height: root.height
            radius: height / 2
            color: Look.accent

            XAnimator on x {
                from: -root.width * 0.3
                to: root.width
                duration: 1400
                loops: Animation.Infinite
                running: root.visible
            }
        }
    }
}
