import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// One of several things to pick from, with a few words about it
AbstractButton {
    id: choice

    property bool chosen: false
    property string detail

    implicitHeight: 40
    Accessible.name: text
    Accessible.role: Accessible.RadioButton
    Accessible.checked: chosen

    background: Rectangle {
        radius: Look.radius
        color: choice.chosen ? Look.accentSoft : "transparent"
        border.width: choice.chosen || choice.visualFocus ? 2 : 1
        border.color: choice.chosen || choice.visualFocus ? Look.accent : Look.border
    }

    contentItem: Item {
        PlainText {
            x: 14
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 28 - detailLabel.width - 10
            text: choice.text
            elide: Text.ElideMiddle
        }

        Muted {
            id: detailLabel
            anchors.right: parent.right
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            text: choice.detail
        }
    }
}
