pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

ScrollPage {
    id: root

    inset: Look.pagePadding - 8

    required property string pkgName

    signal back
    signal openPackage(string name)
    signal showUpdates
    signal editTags

    readonly property packageInfo pkg: lookup(pkgName, Backend.revision)
    readonly property bool known: pkg.name.length > 0
    readonly property bool pending: Backend.pendingCount > 0 && Backend.isPending(pkgName)

    // `revision` only makes the binding look the package up again after a reload.
    function lookup(name: string, revision: int): packageInfo {
        return Backend.package(name)
    }

    TagEditor {
        id: tagEditor
    }

    function tagsOf(name: string, revision: int): list<appTag> {
        return Backend.tags.of(name)
    }

    function optionalDepends(name: string, revision: int): list<optionalDepend> {
        return Backend.optionalDepends(name)
    }

    function size(bytes: real): string {
        return bytes > 0 ? Look.formatSize(bytes) : ""
    }

    property bool showFiles: false
    /// glibc and friends are required by thousands, so the chips are cut off at first
    property bool allDependents: false
    readonly property int dependentLimit: 60

    PackageRelations {
        id: relations
        name: root.pkgName
        revision: Backend.revision
        listFiles: root.showFiles && root.known && !root.pkg.installed
    }

    function removedAt(name: string, revision: int): real {
        return Backend.removedAt(name)
    }

    function isInstalled(name: string, revision: int): bool {
        return Backend.package(name).installed
    }

    // `revision` only makes the binding look again after a change.
    function formerNeeders(name: string, revision: int): list<string> {
        return Backend.formerNeeders(name)
    }

    function date(seconds: real): string {
        return seconds > 0 ? Qt.formatDate(new Date(seconds * 1000)) : ""
    }

    DetailsHero {
        width: parent.width
        iconName: root.pkgName
        title: root.pkg.title
        summary: root.pkg.summary
        source: root.pkg.source
        byline: root.pkg.developer.length > 0 ? root.pkg.developer : root.pkgName
        unavailable: root.known ? "" : qsTr("“%1” is not available in the repositories.").arg(root.pkgName)
        screenshots: root.pkg.screenshots
        lookFor: root.known ? root.pkgName : ""
        lookAt: root.pkg.url
        // without an AppStream entry the summary is the description already
        description: root.pkg.longDescription.length > 0 ? root.pkg.longDescription
            : root.pkg.description !== root.pkg.summary ? root.pkg.description : ""
        onBack: root.back()

        PillButton {
            visible: root.known && !root.pkg.installed && !root.pkg.foreign
            implicitWidth: 164
            size: "large"
            tone: root.pending ? "soft" : "primary"
            text: root.pending ? qsTr("Will be installed") : qsTr("Install")
            onClicked: Backend.togglePending(root.pkgName)
        }

        PillButton {
            visible: root.pkg.installed && root.pkg.upgradable
            implicitWidth: 164
            size: "large"
            text: qsTr("Update system")
            onClicked: root.showUpdates()
        }

        PillButton {
            visible: root.pkg.installed && relations.menuEntry.length > 0
            implicitWidth: 164
            size: "large"
            text: qsTr("Launch")
            onClicked: Backend.launch(relations.menuEntry)
        }

        PillButton {
            visible: root.pkg.installed
            implicitWidth: 164
            tone: "danger"
            text: root.pending ? qsTr("Will be removed") : qsTr("Remove")
            onClicked: Backend.togglePending(root.pkgName)
        }
    }

    Row {
        visible: root.known
        spacing: 8

        Chip {
            text: qsTr("Overview")
            current: !root.showFiles
            onClicked: root.showFiles = false
        }

        Chip {
            text: qsTr("Files")
            current: root.showFiles
            onClicked: root.showFiles = true
        }
    }

    FactsCard {
        visible: root.known && !root.showFiles
        width: parent.width

        InfoItem {
            label: qsTr("Package")
            value: root.pkgName
        }
        InfoItem {
            label: qsTr("Version")
            value: root.pkg.version
        }
        InfoItem {
            label: qsTr("Installed version")
            value: root.pkg.installedVersion
        }
        InfoItem {
            label: qsTr("Repository")
            value: root.pkg.repo
        }
        InfoItem {
            label: qsTr("Download size")
            value: root.size(root.pkg.downloadSize)
        }
        InfoItem {
            label: qsTr("Installed size")
            value: root.size(root.pkg.installSize)
        }
        InfoItem {
            label: qsTr("Build date")
            value: root.date(root.pkg.buildDate)
        }
        InfoItem {
            label: qsTr("Install date")
            value: root.date(root.pkg.installDate)
        }
        InfoItem {
            label: qsTr("Install reason")
            value: !root.pkg.installed ? "" : !root.pkg.dependency ? qsTr("Explicitly installed")
                : root.pkg.orphan ? qsTr("Dependency, no longer needed") : qsTr("Dependency of another package")
        }
        InfoItem {
            label: qsTr("Groups")
            value: root.pkg.groups.join(", ")
        }
        InfoItem {
            label: qsTr("License")
            value: root.pkg.licenses.join(", ")
        }
        InfoItem {
            label: qsTr("Website")
            value: root.pkg.url
            link: true
        }
    }

    Flow {
        visible: root.pkg.installed && !root.showFiles
        width: parent.width
        spacing: 8

        Repeater {
            model: root.tagsOf(root.pkgName, Backend.tags.revision)

            TagPill {
                id: tagPill

                required property appTag modelData

                implicitHeight: 32
                maxWidth: 300
                text: modelData.name
                dotColor: modelData.color
                icon: modelData.icon

                TapHandler {
                    onTapped: tagEditor.edit(tagPill.modelData.name)
                }

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }
            }
        }

        PillButton {
            tone: "soft"
            size: "small"
            text: qsTr("Edit tags")
            onClicked: root.editTags()
        }

        UpdatePaceButton {
            // holding back what the repositories have can break other programs
            visible: Backend.git.packages.some(item => item.name === root.pkgName)
                || (root.pkg.foreign && Backend.aur.installed.some(item => item.name === root.pkgName))
            pkgName: root.pkgName
        }

        PillButton {
            // on a package that nothing needs, the mark would only make it an orphan
            visible: root.pkg.dependency || relations.requiredBy.length > 0 || relations.optionalFor.length > 0
            tone: "soft"
            size: "small"
            text: root.pkg.dependency ? qsTr("Mark as explicitly installed") : qsTr("Mark as dependency")
            onClicked: root.pkg.dependency ? Backend.markExplicit(root.pkgName)
                : Backend.markDependency(root.pkgName, relations.requiredBy, relations.optionalFor)
        }
    }

    Column {
        id: extras
        visible: extraList.count > 0 && !root.showFiles
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Optional dependencies")
        }

        Repeater {
            id: extraList
            model: root.optionalDepends(root.pkgName, Backend.revision)

            Row {
                id: extra

                required property optionalDepend modelData

                spacing: 10

                Chip {
                    id: extraName
                    small: true
                    text: extra.modelData.name
                    onClicked: root.openPackage(extra.modelData.name)
                }

                Pill {
                    id: extraState
                    visible: extra.modelData.installed
                    anchors.verticalCenter: extraName.verticalCenter
                    text: qsTr("Installed")
                    glyph: "M5 12.5l4.5 4.5L19 7"
                    glyphInk: Look.accent
                    ink: Look.text
                }

                CopyLine {
                    anchors.verticalCenter: extraName.verticalCenter
                    width: Math.min(implicitWidth, extras.width - extraName.width - (extraState.visible ? extraState.width + 10 : 0) - 10)
                    text: extra.modelData.description
                    muted: true
                }
            }
        }
    }

    Column {
        visible: root.pkg.depends.length > 0 && !root.showFiles
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Depends on")
        }

        Flow {
            width: parent.width
            spacing: 8

            Repeater {
                model: root.pkg.depends

                Chip {
                    required property string modelData

                    small: true
                    text: modelData
                    onClicked: root.openPackage(modelData)
                }
            }
        }
    }

    Column {
        id: former
        readonly property list<string> names: root.pkg.orphan ? root.formerNeeders(root.pkgName, Backend.revision) : []
        visible: root.pkg.orphan && !root.showFiles
        width: parent.width
        spacing: 10

        SectionTitle {
            text: former.names.length > 1 ? qsTr("Was needed by, oldest removal first") : qsTr("Was needed by")
        }

        Flow {
            visible: former.names.length > 0
            width: parent.width
            spacing: 8

            Repeater {
                model: former.names

                Chip {
                    required property string modelData

                    readonly property bool gone: !root.isInstalled(modelData, Backend.revision)

                    readonly property real removed: root.removedAt(modelData, Backend.revision)

                    small: true
                    text: !gone ? modelData
                        : removed > 0 ? qsTr("%1 (removed %2)").arg(modelData).arg(root.date(removed))
                        : qsTr("%1 (removed)").arg(modelData)
                    onClicked: root.openPackage(modelData)
                }
            }
        }

        CopyText {
            visible: former.names.length === 0
            width: parent.width
            text: qsTr("Forklift has no record of this. It only knows what it saw installed.")
            muted: true
        }
    }

    Column {
        visible: relations.requiredBy.length > 0 && !root.showFiles
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Required by")
        }

        Flow {
            width: parent.width
            spacing: 8

            Repeater {
                model: root.allDependents ? relations.requiredBy : relations.requiredBy.slice(0, root.dependentLimit)

                Chip {
                    required property string modelData

                    small: true
                    text: modelData
                    onClicked: root.openPackage(modelData)
                }
            }

            Chip {
                visible: !root.allDependents && relations.requiredBy.length > root.dependentLimit
                text: qsTr("Show all (%1)").arg(relations.requiredBy.length)
                onClicked: root.allDependents = true
            }
        }
    }

    Column {
        visible: relations.provides.length > 0 && !root.showFiles
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Provides")
        }

        CopyText {
            width: parent.width
            text: relations.provides.join("   ·   ")
            color: Look.text
            muted: true
        }
    }

    PackageFiles {
        visible: root.known && root.showFiles
        width: parent.width
        height: Math.max(320, root.height - 120)
        installed: root.pkg.installed
        loading: relations.loading
        files: root.pkg.installed ? relations.files : relations.listedFiles
        listsDownloaded: relations.listsDownloaded
        listedVersion: relations.listedVersion
        repoVersion: root.pkg.version
    }
}
