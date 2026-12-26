import QtQuick
import CachyOS.PackageInstaller

ActionBar {
    id: root

    /// Nothing can be started: the databases cannot be read, or an AUR review is open already.
    property bool canApply: true

    signal view
    signal apply

    function isRemoval(change: pendingPython): bool {
        return change.action === "remove" || change.action === "take";
    }

    text: qsTr("Pending: %1").arg(Backend.pendingCount)
    names: Backend.pendingInstall.concat(Backend.pendingFlatpak.filter(app => !app.removal).map(app => app.title))
        .concat(Backend.pendingAur.map(pkg => pkg.name), Backend.pendingPython.filter(pkg => !root.isRemoval(pkg)).map(pkg => pkg.name)).map(name => "+ " + name)
        .concat(Backend.pendingRemove.concat(Backend.pendingFlatpak.filter(app => app.removal).map(app => app.title))
            .concat(Backend.pendingPython.filter(pkg => root.isRemoval(pkg)).map(pkg => pkg.name))
            .map(name => "− " + name)).join("   ")

    PillButton {
        tone: "soft"
        size: "small"
        text: qsTr("Clear")
        onClicked: Backend.clearPending()
    }

    PillButton {
        tone: "soft"
        size: "small"
        text: qsTr("View")
        onClicked: root.view()
    }

    PillButton {
        size: "small"
        enabled: root.canApply
        text: qsTr("Apply")
        onClicked: root.apply()
    }
}
