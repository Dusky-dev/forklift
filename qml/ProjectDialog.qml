pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Takes the link of a project, shows what its newest release has to offer and adds what is picked
Sheet {
    id: root

    readonly property AppImageClient client: Backend.appImages

    // Arch packages, and following a project without installing anything, are offered too
    property bool everything: false
    // the program in a bin folder that a project is looked for, instead of adding anything
    property binaryItem program
    readonly property bool linking: program.path.length > 0
    // which file of the release is taken: the AppImages first, then the packages and the programs; the number
    // after the last one is for none of them, the one after that for the source code and the last for a clone
    property int picked: 0

    readonly property int appImageCount: linking ? 0 : client.offer.files.length
    readonly property int packageCount: everything && !linking ? client.offer.packages.length : 0
    readonly property int programCount: everything || linking ? client.offer.programs.length : 0
    readonly property int fileCount: appImageCount + packageCount + programCount
    readonly property bool followable: everything && !linking && client.offer.release.length > 0
    readonly property bool following: followable && picked === fileCount
    readonly property bool building: followable && picked === fileCount + 1
    // works without any release too
    readonly property bool cloneable: everything && !linking && client.offer.source.length > 0
    readonly property bool cloning: cloneable && (picked === fileCount + 2 || (!followable && fileCount === 0))
    readonly property bool packaged: packageCount > 0 && picked >= appImageCount && picked < appImageCount + packageCount
    readonly property bool plain: programCount > 0 && picked >= appImageCount + packageCount && picked < fileCount

    // the source code of the project is to be cloned into a folder
    signal cloneWanted(string link)

    function openToLink(item: binaryItem): void {
        program = item;
        open();
    }

    component Choice: AbstractButton {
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

    firstButton: linkField
    onOpened: linkField.selectAll()
    onClosed: root.client.clearOffer()

    Connections {
        target: root.client

        function onOfferChanged(): void {
            root.picked = root.linking ? 0 : root.client.offer.preferred;
        }
    }

    contentItem: Column {
        id: projectBody
        spacing: 14

        Heading {
            width: projectBody.width
            text: root.linking ? qsTr("Link %1 to a project").arg(root.program.name) : root.everything ? qsTr("Add a project") : qsTr("Add an AppImage from a project")
        }

        Muted {
            width: projectBody.width
            text: root.linking
                ? (root.program.system ? qsTr("Give the link of the project on GitHub, Codeberg or GitLab.com that %1 is from, then pick the file it comes in. You will hear of new releases; the file is not changed.")
                    : qsTr("Give the link of the project on GitHub, Codeberg or GitLab.com that %1 is from, then pick the file it comes in. Nothing is changed until you update it.")).arg(root.program.location)
                : root.everything
                ? qsTr("Give the link of a project on GitHub, Codeberg or GitLab.com. You can install an AppImage, an Arch package or a plain program of its newest release, build it from source if it has a recipe for that, clone its source code into a folder, or only be told about new releases.")
                : qsTr("Give the link of a project on GitHub, Codeberg or GitLab.com that publishes AppImage files. The file of its newest release is downloaded, and newer releases are offered on this page as updates.")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Row {
            width: projectBody.width
            spacing: 10

            TextInputField {
                id: linkField
                width: projectBody.width - lookUp.width - 10
                placeholderText: "https://github.com/owner/project"
                Accessible.name: qsTr("Link of the project")
                onAccepted: if (lookUp.enabled) lookUp.clicked()
            }

            PillButton {
                id: lookUp
                enabled: linkField.text.trim().length > 0 && !root.client.lookingUp
                tone: "soft"
                text: qsTr("Look up")
                onClicked: root.client.lookUp(linkField.text, preReleases.checked)
            }
        }

        OptionRow {
            id: preReleases
            width: projectBody.width
            text: qsTr("Include pre-releases, now and for later updates")
            // the answer on screen is to the other question
            onToggled: if (root.client.offer.source.length > 0 && lookUp.enabled) lookUp.clicked()
        }

        Row {
            visible: root.client.lookingUp
            spacing: 10

            BusyIndicator {
                width: 22
                height: 22
                running: root.client.lookingUp
            }

            Muted {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Looking up the project…")
            }
        }

        PlainText {
            visible: text.length > 0 && root.packageCount + root.programCount === 0
            width: projectBody.width
            text: !root.linking || root.client.offer.release.length === 0 ? root.client.offer.error
                : qsTr("The newest release of %1 (%2) has no program for this computer.").arg(root.client.offer.source).arg(root.client.offer.release)
            color: root.followable ? Look.textMuted : Look.danger
            wrapMode: Text.WordWrap
        }

        Column {
            visible: root.fileCount > 0 || root.followable || root.cloneable
            width: projectBody.width
            spacing: 8

            PlainText {
                visible: root.client.offer.release.length > 0
                width: projectBody.width
                text: qsTr("Release %1 of %2").arg(root.client.offer.release).arg(root.client.offer.source)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            // a release can carry many files
            CappedList {
                visible: root.fileCount > 0
                width: projectBody.width
                spacing: 8

                Repeater {
                    model: root.linking ? [] : root.client.offer.files

                    Choice {
                        required property appImageChoice modelData
                        required property int index

                        width: projectBody.width
                        text: modelData.name
                        detail: modelData.size
                        chosen: index === root.picked
                        onClicked: root.picked = index
                    }
                }

                Repeater {
                    model: root.packageCount > 0 ? root.client.offer.packages : []

                    Choice {
                        required property appImageChoice modelData
                        required property int index

                        width: projectBody.width
                        text: modelData.name
                        detail: [qsTr("Arch package"), modelData.size].filter(part => part.length > 0).join(" · ")
                        chosen: index + root.appImageCount === root.picked
                        onClicked: root.picked = index + root.appImageCount
                    }
                }

                Repeater {
                    model: root.programCount > 0 ? root.client.offer.programs : []

                    Choice {
                        required property appImageChoice modelData
                        required property int index
                        readonly property int number: index + root.appImageCount + root.packageCount

                        width: projectBody.width
                        text: modelData.name
                        detail: [qsTr("Program"), modelData.size].filter(part => part.length > 0).join(" · ")
                        chosen: number === root.picked
                        onClicked: root.picked = number
                    }
                }
            }

            Choice {
                visible: root.followable
                width: projectBody.width
                text: qsTr("Build from source")
                detail: qsTr("Needs a PKGBUILD in the project")
                chosen: root.building
                onClicked: root.picked = root.fileCount + 1
            }

            Choice {
                visible: root.cloneable
                width: projectBody.width
                text: qsTr("Clone into a folder")
                detail: qsTr("Its newest source code, with git")
                chosen: root.cloning
                onClicked: root.picked = root.fileCount + 2
            }

            Choice {
                visible: root.followable
                width: projectBody.width
                text: qsTr("Only tell me about new releases")
                detail: qsTr("Nothing is installed")
                chosen: root.following
                onClicked: root.picked = root.fileCount
            }

            Muted {
                visible: !root.following && !root.linking && (root.cloning || root.fileCount > 0 || root.building)
                width: projectBody.width
                text: root.cloning ? qsTr("You pick the folder next. Nothing is built or run, and new commits are offered on this page as updates.")
                    : root.building ? qsTr("The source code is downloaded and its recipe shown to you before anything runs. The build runs in a sandbox without access to your home folder.")
                    : root.packaged ? qsTr("The package is downloaded and shown to you before anything is installed. It does not come from the repositories, so only go on with projects you trust.")
                    : root.plain ? qsTr("The file is downloaded and its programs shown to you before any is copied to %1. Nobody has checked them and they are not sandboxed, so only go on with projects you trust.").arg(Backend.binaries.folder)
                    : qsTr("The file is saved in %1 and added to your menu. To read its name and icon the file itself is run right away, so only add projects you trust: nobody has checked this program and it is not sandboxed.").arg(root.client.directory)
                font.pixelSize: Look.fontBody
                lineHeight: 1.25
                wrapMode: Text.WordWrap
            }

            Notice {
                width: projectBody.width
                tone: Notice.Warning
                text: root.cloning || root.building || root.packaged || root.plain || (root.client.offer.files[root.picked]?.verifiable ?? true) ? ""
                    : qsTr("No checksum is listed for this file, so a damaged or exchanged download would not be noticed.")
            }
        }

        Row {
            anchors.right: projectBody.right
            spacing: 10

            PillButton {
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                enabled: root.following || root.cloning || (root.plain ? root.linking || Backend.binaries.subject.length === 0 : root.building ? Backend.source.subject.length === 0 && !Backend.source.checking : root.packaged ? Backend.git.subject.length === 0 : root.appImageCount > 0 && !root.client.busy)
                text: root.linking ? qsTr("Link") : root.cloning ? qsTr("Choose folder…") : root.following ? qsTr("Follow") : root.building || root.plain || root.packaged ? qsTr("Download and review") : qsTr("Download and add")
                onClicked: {
                    const offer = root.client.offer;
                    const program = root.picked - root.appImageCount - root.packageCount;
                    if (root.linking)
                        Backend.linkProgram(root.program.path, program);
                    else if (root.cloning)
                        ; // once this is closed
                    else if (root.plain)
                        Backend.fetchProgram(program);
                    else if (root.following)
                        Backend.git.follow(offer.source, offer.preReleases, offer.release);
                    else if (root.building)
                        Backend.fetchSource();
                    else if (root.packaged)
                        Backend.fetchOffered(root.picked - root.appImageCount);
                    else
                        root.client.addOffered(root.picked);
                    const cloned = root.cloning ? offer.source : "";
                    root.close();
                    if (cloned.length > 0)
                        root.cloneWanted(cloned);
                }
            }
        }
    }
}
