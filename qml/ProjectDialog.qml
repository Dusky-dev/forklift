pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Takes the link of a project, shows what its newest release has to offer and adds what is picked
Sheet {
    id: root

    readonly property AppImageClient client: Backend.appImages

    // following a project without installing anything is offered too
    property bool canFollow: false
    // which file of the release is taken; the number after the last one is for none of them
    property int picked: 0

    readonly property bool followable: canFollow && client.offer.release.length > 0
    readonly property bool following: followable && picked === client.offer.files.length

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
            root.picked = root.client.offer.preferred;
        }
    }

    contentItem: Column {
        id: projectBody
        spacing: 14

        Heading {
            width: projectBody.width
            text: root.canFollow ? qsTr("Add a project") : qsTr("Add an AppImage from a project")
        }

        Muted {
            width: projectBody.width
            text: root.canFollow
                ? qsTr("Give the link of a project on GitHub, Codeberg or GitLab.com. You can install the AppImage of its newest release or only be told about new releases.")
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
            visible: text.length > 0
            width: projectBody.width
            text: root.client.offer.error
            color: root.followable ? Look.textMuted : Look.danger
            wrapMode: Text.WordWrap
        }

        Column {
            visible: root.client.offer.files.length > 0 || root.followable
            width: projectBody.width
            spacing: 8

            PlainText {
                width: projectBody.width
                text: qsTr("Release %1 of %2").arg(root.client.offer.release).arg(root.client.offer.source)
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            // a release can carry many files
            CappedList {
                visible: root.client.offer.files.length > 0
                width: projectBody.width
                spacing: 8

                Repeater {
                    model: root.client.offer.files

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
            }

            Choice {
                visible: root.followable
                width: projectBody.width
                text: qsTr("Only tell me about new releases")
                detail: qsTr("Nothing is installed")
                chosen: root.following
                onClicked: root.picked = root.client.offer.files.length
            }

            Muted {
                visible: !root.following
                width: projectBody.width
                text: qsTr("The file is saved in %1 and added to your menu. To read its name and icon the file itself is run right away, so only add projects you trust: nobody has checked this program and it is not sandboxed.").arg(root.client.directory)
                font.pixelSize: Look.fontBody
                lineHeight: 1.25
                wrapMode: Text.WordWrap
            }

            Notice {
                width: projectBody.width
                tone: Notice.Warning
                text: root.client.offer.files[root.picked]?.verifiable ?? true ? ""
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
                enabled: root.following || (root.client.offer.files.length > 0 && !root.client.busy)
                text: root.following ? qsTr("Follow") : qsTr("Download and add")
                onClicked: {
                    const offer = root.client.offer;
                    if (root.following)
                        Backend.git.follow(offer.source, offer.preReleases, offer.release);
                    else
                        root.client.addOffered(root.picked);
                    root.close();
                }
            }
        }
    }
}
