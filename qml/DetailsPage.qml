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

    readonly property packageInfo pkg: lookup(pkgName, Backend.revision)
    readonly property bool known: pkg.name.length > 0
    readonly property bool selected: Backend.selectedCount > 0 && Backend.isSelected(pkgName)

    // `revision` only makes the binding look the package up again after a reload.
    function lookup(name: string, revision: int): packageInfo {
        return Backend.package(name)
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
        // without an AppStream entry the summary is the description already
        description: root.pkg.longDescription.length > 0 ? root.pkg.longDescription
            : root.pkg.description !== root.pkg.summary ? root.pkg.description : ""
        onBack: root.back()

        PillButton {
            visible: !root.pkg.installed
            implicitWidth: 164
            size: "large"
            text: qsTr("Install")
            onClicked: Backend.install(root.pkgName)
        }

        PillButton {
            visible: root.pkg.installed && root.pkg.upgradable
            implicitWidth: 164
            size: "large"
            text: qsTr("Update system")
            onClicked: root.showUpdates()
        }

        PillButton {
            visible: root.pkg.installed
            implicitWidth: 164
            tone: "danger"
            text: qsTr("Remove")
            onClicked: Backend.remove(root.pkgName)
        }

        PillButton {
            visible: root.known && (root.pkg.installed || !root.pkg.foreign)
            implicitWidth: 164
            tone: root.selected && root.pkg.installed ? "danger" : "soft"
            text: root.pkg.installed
                ? (root.selected ? qsTr("In removal") : qsTr("Add to removal"))
                : (root.selected ? qsTr("Selected") : qsTr("Add to install"))
            onClicked: Backend.toggleSelected(root.pkgName)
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
            label: qsTr("License")
            value: root.pkg.licenses.join(", ")
        }
        InfoItem {
            label: qsTr("Website")
            value: root.pkg.url
            link: true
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

        Muted {
            width: parent.width
            text: relations.provides.join("   ·   ")
            color: Look.text
            wrapMode: Text.WordWrap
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
