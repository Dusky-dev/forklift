pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// A package file that was downloaded from a project, to be read before it is installed
ScrollPage {
    id: root

    readonly property packageReview info: Backend.git.review
    readonly property bool update: info.installedVersion.length > 0
    readonly property bool changed: info.changes.length > 0

    property bool leaving: false
    // the files without a package that the user agreed to lose
    property list<string> given
    // pacman refuses to install over one in /usr/bin
    readonly property bool blocked: info.strays.some(path => path.startsWith("/usr/bin/") && !given.includes(path))

    signal back

    inset: Look.pagePadding - 8
    spacing: 20

    // It was installed, or another one took its place, or it was gone back to after the review had
    // ended. Another page may be on top, as the window can be used while a package is installed.
    function backIfDone(): void {
        if (info.name.length === 0 && !leaving && StackView.view !== null && StackView.view.currentItem === root)
            back();
    }

    onInfoChanged: backIfDone()
    StackView.onActivating: Qt.callLater(backIfDone)
    Component.onCompleted: {
        Backend.openPackageReview();
        Qt.callLater(backIfDone);
    }
    Component.onDestruction: {
        leaving = true;
        Backend.leavePackageReview();
    }

    component Paragraph: PlainText {
        color: Look.textMuted
        wrapMode: Text.WordWrap
    }

    PageHeader {
        x: 0
        y: 0
        width: parent.width
        title: root.update ? qsTr("Review the update of %1").arg(root.info.name) : qsTr("Review %1").arg(root.info.name)
        subtitle: root.info.description
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Back")
                onClicked: root.back()
            }
        ]
    }

    Notice {
        width: parent.width
        tone: Notice.Danger
        text: root.info.problem
    }

    Repeater {
        model: root.info.warnings

        Notice {
            required property string modelData

            width: parent.width
            tone: Notice.Warning
            text: modelData
        }
    }

    ScanNotice {
        width: parent.width
        scan: Backend.git.scan
        sha256: root.info.sha256
    }

    Screenshots {
        width: parent.width
        title: root.info.name
        lookFor: root.info.name
        lookAt: root.info.page.length > 0 ? "https://" + root.info.page : ""
    }

    FactsCard {
        width: parent.width

        InfoItem {
            label: qsTr("Version")
            value: root.update ? root.info.installedVersion + "  →  " + root.info.version : root.info.version
        }
        InfoItem {
            label: root.info.fromSource ? qsTr("Built from") : root.info.wrapped ? qsTr("Programs from") : qsTr("Downloaded from")
            value: qsTr("%1, release %2").arg(root.info.page).arg(root.info.release)
        }
        InfoItem {
            visible: !root.info.fromSource && !root.info.wrapped
            label: qsTr("Built by")
            value: root.info.packager
        }
        InfoItem {
            label: qsTr("Built on")
            value: root.info.built
        }
        InfoItem {
            label: qsTr("Installed size")
            value: root.info.size
        }
        InfoItem {
            label: qsTr("Website")
            value: root.info.url
            link: true
        }
        InfoItem {
            label: qsTr("Needs")
            value: root.info.depends
            width: 460
        }
    }

    Column {
        id: powers
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("What it can do as root")
        }

        Paragraph {
            width: powers.width
            text: root.info.wrapped ? qsTr("Forklift made this package on this computer. All it does is put the programs into /usr/bin. Nobody at CachyOS or Arch has checked them, and they run with the rights of whoever starts them.")
                : root.info.fromSource ? qsTr("Installing a package writes to the system as root. It was built on this computer, but nobody at CachyOS or Arch has checked the source code.")
                : qsTr("Installing a package writes to the system as root. Nobody at CachyOS or Arch has checked this one, and who built it is only what the file says.")
        }

        Repeater {
            model: root.info.exposures

            Notice {
                required property string modelData

                width: powers.width
                tone: Notice.Warning
                text: modelData
            }
        }

        Paragraph {
            visible: root.info.exposures.length === 0
            width: powers.width
            text: root.info.script.length > 0 ? qsTr("Apart from the script below, no file in it starts by itself or changes anyone's rights.")
                : qsTr("It has no install script, and no file in it starts by itself or changes anyone's rights.")
        }
    }

    Column {
        id: script
        visible: root.info.script.length > 0 || root.changed
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Install script")
        }

        Paragraph {
            width: script.width
            text: qsTr("pacman runs this script as root when the package is installed, updated or removed. Read it before you continue.")
        }

        Card {
            visible: root.info.findings.length > 0
            width: script.width
            height: findingList.height

            FindingList {
                id: findingList
                width: script.width
                findings: root.info.findings
                onReveal: (file, line) => root.contentY = Math.max(0, Math.min(root.contentHeight - root.height,
                    code.mapToItem(root.contentItem, 0, code.lineY(line)).y - 80))
            }
        }

        Paragraph {
            visible: root.changed
            width: script.width
            text: qsTr("What changed in it since version %1:").arg(root.info.installedVersion)
        }

        CodeView {
            visible: root.changed
            width: script.width
            accessibleName: qsTr("Changes of the install script")
            text: root.info.changes
            runs: root.info.changeRuns
            numbered: false
        }

        Paragraph {
            visible: root.changed && root.info.script.length > 0
            width: script.width
            text: qsTr("The whole script:")
        }

        CodeView {
            id: code
            visible: root.info.script.length > 0
            width: script.width
            accessibleName: qsTr("Install script")
            text: root.info.script
            marks: root.info.findings.filter(finding => finding.line > 0)
        }
    }

    Column {
        id: strays
        visible: root.info.strays.length > 0 && root.info.problem.length === 0
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Files in the way")
        }

        Paragraph {
            width: strays.width
            text: qsTr("These are there already and belong to no package. One in /usr/bin has to be replaced to go on. One in /usr/local/bin would usually be started instead of the new program. They cannot be brought back.")
        }

        Repeater {
            model: root.info.strays

            ReviewCheckBox {
                required property string modelData

                text: modelData.startsWith("/usr/bin/") ? qsTr("Replace %1").arg(modelData) : qsTr("Delete %1").arg(modelData)
                checked: root.given.includes(modelData)
                onToggled: root.given = checked ? root.given.concat([modelData]) : root.given.filter(path => path !== modelData)
            }
        }
    }

    Row {
        anchors.right: parent.right
        spacing: 10

        PillButton {
            tone: "soft"
            text: qsTr("Cancel")
            onClicked: root.back()
        }

        PillButton {
            visible: root.info.problem.length === 0
            enabled: !root.blocked && Backend.transaction.state !== Transaction.Running
            tone: root.given.length > 0 || Backend.git.scan.hits.length > 0 ? "danger" : "primary"
            text: root.update ? qsTr("Install this update") : qsTr("Install")
            onClicked: Backend.installReviewed(root.given)
        }
    }
}
