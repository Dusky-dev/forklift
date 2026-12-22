import QtQuick

// A switch with its label
Item {
    id: option

    property alias text: optionLabel.text
    property bool checked: false

    signal toggled

    implicitHeight: Math.max(optionLabel.implicitHeight, optionSwitch.implicitHeight)

    PlainText {
        id: optionLabel
        anchors.verticalCenter: option.verticalCenter
        width: option.width - optionSwitch.width - 12
        wrapMode: Text.WordWrap
    }

    Toggle {
        id: optionSwitch
        anchors.right: option.right
        anchors.verticalCenter: option.verticalCenter
        active: option.checked
        name: optionLabel.text
        onClicked: {
            option.checked = !option.checked;
            option.toggled();
        }
    }
}
