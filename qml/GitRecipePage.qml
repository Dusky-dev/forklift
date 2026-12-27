pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The build recipe of a project, to be read before it is run
ScrollPage {
    id: root

    readonly property SourceClient client: Backend.source
    readonly property recipeReview info: client.review
    readonly property bool update: info.installedVersion.length > 0
    readonly property bool changesOnly: info.changes.length > 0
    readonly property bool dangerous: info.findings.some(finding => finding.severity === "danger")

    property bool leaving: false
    readonly property bool busy: Backend.transaction.state === Transaction.Running

    signal back

    inset: Look.pagePadding - 8
    spacing: 20

    // The package was installed, or the project is not wanted any more. Another page may be on top
    // of this one, as the window can be used while a build runs.
    function backIfDone(): void {
        if (info.name.length === 0 && !leaving && StackView.view !== null && StackView.view.currentItem === root)
            back();
    }

    onInfoChanged: Qt.callLater(backIfDone)
    StackView.onActivating: Qt.callLater(backIfDone)
    Component.onCompleted: {
        Backend.openRecipe();
        Qt.callLater(backIfDone);
    }
    // left with the back key or for another tab
    Component.onDestruction: {
        leaving = true;
        Backend.leaveRecipe();
    }

    function labelOf(recipe: string): string {
        return recipe === ":release" ? qsTr("PKGBUILD of the release files") : recipe;
    }

    function reveal(file: string, line: int): void {
        let view = file === "PKGBUILD" ? pkgbuild : null;
        for (let i = 0; view === null && i < fileViews.count; ++i) {
            const section = fileViews.itemAt(i) as FileSection;
            if (section && section.name === file)
                view = section.view;
        }
        if (view !== null && line > 0)
            contentY = Math.max(0, Math.min(view.mapToItem(contentItem, 0, view.lineY(line)).y - height / 3, contentHeight - height));
    }

    component Paragraph: PlainText {
        color: Look.textMuted
        wrapMode: Text.WordWrap
    }

    component FileSection: Column {
        id: section

        required property string name
        required property string text
        readonly property alias view: fileView

        spacing: 10

        SectionTitle {
            text: section.name
        }

        Paragraph {
            width: section.width
            text: section.name.endsWith(".install") ? qsTr("This script runs as administrator when the package is installed, updated or removed.")
                : qsTr("This file is installed with the package and can start programs.")
        }

        CodeView {
            id: fileView
            width: section.width
            accessibleName: section.name
            text: section.text
            marks: root.info.findings.filter(finding => finding.file === section.name && finding.line > 0)
        }
    }

    PageHeader {
        x: 0
        y: 0
        width: parent.width
        title: root.update ? qsTr("Review the update of %1").arg(root.info.name) : qsTr("Build %1 from source").arg(root.info.name)
        subtitle: qsTr("%1, release %2").arg(root.info.page).arg(root.info.release)
            + (root.info.revision.length > 0 ? " · " + qsTr("revision %1").arg(root.info.revision.substring(0, 7)) : "")
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Back")
                onClicked: root.back()
            }
        ]
    }

    Column {
        id: recipes
        visible: root.info.recipes.length > 1
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Recipe")
        }

        Paragraph {
            width: recipes.width
            text: qsTr("This project has several recipes. Pick the one to build.")
        }

        Flow {
            width: recipes.width
            spacing: 8

            Repeater {
                model: root.info.recipes

                PillButton {
                    required property string modelData

                    enabled: !root.client.checking && !root.busy
                    size: "small"
                    tone: modelData === root.info.recipe ? "primary" : "soft"
                    text: root.labelOf(modelData)
                    onClicked: {
                        reviewBox.checked = false;
                        root.client.choose(modelData);
                    }
                }
            }
        }
    }

    Notice {
        width: parent.width
        text: root.info.newest ? qsTr("This recipe builds the newest source code of the project, which can be newer than release %1.").arg(root.info.release) : ""
    }

    Column {
        id: checks
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Things to check")
        }

        Paragraph {
            width: checks.width
            text: root.info.findings.length > 0
                ? qsTr("An automatic check marked the points below. It only knows common tricks and cannot tell you that a recipe is safe, so read it as well.")
                : qsTr("The automatic check found nothing unusual. It only knows common tricks and cannot tell you that a recipe is safe, so still read it.")
        }

        Card {
            visible: root.info.findings.length > 0
            width: checks.width
            height: findingList.height

            FindingList {
                id: findingList
                width: checks.width
                findings: root.info.findings
                onReveal: (file, line) => root.reveal(file, line)
            }
        }

        Paragraph {
            visible: root.info.hosts.length > 0
            width: checks.width
            text: qsTr("Downloads its sources from: %1").arg(root.info.hosts.join(", "))
        }

        Paragraph {
            width: checks.width
            text: qsTr("The build runs in a sandbox: it cannot see your home folder or your other programs, but it does have network access. The app that comes out is not sandboxed, and its source code is not shown here.")
        }
    }

    Column {
        id: changed
        visible: root.changesOnly || root.info.unchanged
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Changes since version %1").arg(root.info.installedVersion)
        }

        Paragraph {
            width: changed.width
            text: root.info.unchanged ? qsTr("The recipe is the one you built that version with. The source code it builds is another one.")
                : qsTr("What changed in the recipe since the version you have installed. The source code it builds can change without showing up here.")
        }

        CodeView {
            visible: root.changesOnly
            width: changed.width
            accessibleName: qsTr("Changes of the recipe")
            text: root.info.changes
            runs: root.info.changeRuns
            numbered: false
        }
    }

    Column {
        id: whole
        width: parent.width
        spacing: 10

        SectionTitle {
            text: "PKGBUILD"
        }

        Paragraph {
            width: whole.width
            text: qsTr("This script runs on your computer when the package is built. Read it before you continue.")
        }

        CodeView {
            id: pkgbuild
            width: whole.width
            accessibleName: "PKGBUILD"
            text: root.info.pkgbuild
            marks: root.info.findings.filter(finding => finding.file === "PKGBUILD" && finding.line > 0)
        }
    }

    Repeater {
        id: fileViews
        model: root.info.files

        FileSection {
            required property scriptFile modelData

            width: whole.width
            name: modelData.name
            text: modelData.text
        }
    }

    Column {
        id: confirmation
        width: parent.width
        spacing: 10

        ReviewCheckBox {
            id: reviewBox
            enabled: root.info.pkgbuild.length > 0
            text: root.info.files.length > 0 ? qsTr("I have read the PKGBUILD and the files above, and trust them") : qsTr("I have read the PKGBUILD and trust it")
        }

        Notice {
            width: confirmation.width
            tone: Notice.Danger
            text: root.client.problem
        }

        Row {
            spacing: 12

            PillButton {
                size: "large"
                enabled: reviewBox.checked && !root.client.checking && !root.busy
                tone: root.dangerous ? "danger" : "primary"
                text: root.update ? qsTr("Build the update") : qsTr("Build")
                onClicked: root.client.accept()
            }

            PillButton {
                size: "large"
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.back()
            }

            BusyIndicator {
                visible: root.client.checking
                width: 28
                height: 28
                running: visible
                anchors.verticalCenter: parent.verticalCenter
            }

            Muted {
                visible: root.client.checking
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Checking what the build needs…")
            }
        }
    }
}
