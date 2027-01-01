import QtQuick
import CachyOS.PackageInstaller

// How many days an app waits before it is updated again
Column {
    id: root

    /// 0 when updates are taken as they come.
    readonly property int days: wait.checked ? Number(number.text) : 0
    readonly property bool acceptable: !wait.checked || number.acceptableInput

    signal accepted

    function load(days: int): void {
        wait.checked = days > 0;
        number.text = days > 0 ? days : 7;
    }

    spacing: 8

    OptionRow {
        id: wait
        width: root.width
        text: qsTr("Update only every few days")
    }

    Row {
        visible: wait.checked
        spacing: 10

        TextInputField {
            id: number
            width: 84
            horizontalAlignment: TextInput.AlignHCenter
            inputMethodHints: Qt.ImhDigitsOnly
            validator: IntValidator {
                bottom: 1
                top: Backend.pace.maxDays
            }
            Accessible.name: qsTr("Days between updates")
            onAccepted: root.accepted()
        }

        PlainText {
            anchors.verticalCenter: number.verticalCenter
            text: qsTr("days between updates")
        }
    }

    Muted {
        width: root.width
        text: qsTr("The days count from the last update. Until then an update is still listed on the Updates page, but greyed out and not ticked.")
        wrapMode: Text.WordWrap
    }
}
