import QtQuick
import CachyOS.PackageInstaller

// On the page of a package: says how often it is updated, and changes that
PillButton {
    id: root

    required property string pkgName
    readonly property string key: "pacman:" + pkgName
    readonly property int days: Backend.pace.days[key] ?? 0

    tone: "soft"
    size: "small"
    text: days > 0 ? qsTr("Updates every %n day(s)", "", days) : qsTr("Update every few days…")
    onClicked: dialog.openFor(key, pkgName)

    UpdatePaceDialog {
        id: dialog
    }
}
