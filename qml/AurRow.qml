import QtQuick
import CachyOS.PackageInstaller

// A package of the AUR in a list of them, with its state or what speaks for it at the end.
PackageRow {
    id: root

    required property aurPackage modelData
    /// Names the version of an installed package rather than only that it is installed.
    property bool showVersion: false

    pkgName: modelData.name
    title: modelData.name
    summary: modelData.description
    source: "aur"
    waitsUntil: modelData.upgradable && !modelData.heldBack ? Backend.pace.waiting["pacman:" + modelData.name] ?? "" : ""
    trailing: modelData.upgradable && modelData.heldBack ? qsTr("%1, held back").arg(modelData.installedVersion)
        // the AUR names no newer version, only its source has new commits
        : modelData.newSource ? qsTr("%1 → newest commit").arg(modelData.installedVersion)
        : modelData.upgradable ? modelData.installedVersion + " → " + modelData.version
        : modelData.installed ? (showVersion ? modelData.installedVersion : qsTr("Installed"))
        : modelData.inRepos ? qsTr("In the repositories")
        : modelData.outOfDate ? qsTr("Out of date")
        : qsTr("%1 · %n vote(s)", "", modelData.votes).arg(modelData.version)
    trailingColor: (modelData.upgradable && !modelData.heldBack) || (modelData.outOfDate && !modelData.installed)
        ? Look.warning : Look.textMuted
    Accessible.description: modelData.upgradable && modelData.heldBack
        ? qsTr("Version %1 is held back in pacman.conf").arg(modelData.version)
        : modelData.newSource ? qsTr("Update from %1 to the newest commit of its source").arg(modelData.installedVersion)
        : modelData.upgradable ? qsTr("Update from %1 to %2").arg(modelData.installedVersion).arg(modelData.version) : ""
    queueable: true
    queued: Backend.pendingCount > 0 && Backend.isAurPending(modelData.name)
    forRemoval: modelData.installed
    onToggleQueued: Backend.toggleAurPending(modelData)
}
