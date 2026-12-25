pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Shown on the first start: the choices worth making before using the app. Each switch
// works at once and is the same setting as on the Settings page.
Dialog {
    id: root

    maxWidth: 640
    height: Math.min((Overlay.overlay?.height ?? Infinity) - 80, implicitHeight)
    closePolicy: Popup.CloseOnEscape

    onClosed: Backend.finishWelcome()
    // once the window is there, which the dialog is centred in
    Component.onCompleted: if (Backend.welcomeNeeded) Qt.callLater(open)
    onOpened: start.forceActiveFocus(Qt.TabFocusReason)

    component Option: Item {
        id: option

        required property string title
        required property string description
        property string warning
        required property bool active

        signal toggled

        width: choices.width
        height: Math.max(texts.height, toggle.height)

        Column {
            id: texts
            width: option.width - toggle.width - 20
            anchors.verticalCenter: option.verticalCenter
            spacing: 2

            PlainText {
                width: texts.width
                text: option.title
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
            }

            Muted {
                width: texts.width
                text: option.description
                wrapMode: Text.WordWrap
            }

            Muted {
                visible: option.warning.length > 0
                width: texts.width
                text: option.warning
                color: Look.warning
                wrapMode: Text.WordWrap
            }
        }

        Toggle {
            id: toggle
            anchors.right: option.right
            anchors.verticalCenter: option.verticalCenter
            active: option.active
            name: option.title
            onClicked: option.toggled()
        }
    }

    contentItem: Item {
        implicitHeight: intro.height + choices.implicitHeight + start.height + 36

        Column {
            id: intro
            width: parent.width
            spacing: 6

            Heading {
                width: intro.width
                text: qsTr("Welcome to Forklift")
                wrapMode: Text.WordWrap
            }

            Muted {
                width: intro.width
                text: qsTr("Choose what you want to use. You can change all of it later in Settings.")
                font.pixelSize: Look.fontBody
                wrapMode: Text.WordWrap
            }
        }

        Flickable {
            id: view
            anchors.top: intro.bottom
            anchors.topMargin: 18
            anchors.bottom: start.top
            anchors.bottomMargin: 18
            width: parent.width
            contentHeight: choices.height
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            ScrollBar.vertical: ScrollBar {}

            WheelScroll {}

            Column {
                id: choices
                width: view.width
                spacing: 10

                SectionTitle {
                    text: qsTr("Appearance")
                }

                Row {
                    spacing: 8

                    Repeater {
                        model: ListModel {
                            ListElement { mode: "system"; label: qsTr("Follow the desktop") }
                            ListElement { mode: "light"; label: qsTr("Light") }
                            ListElement { mode: "dark"; label: qsTr("Dark") }
                        }

                        PillButton {
                            required property string mode
                            required property string label
                            readonly property bool current: Look.settings.mode === mode

                            text: label
                            tone: current ? "primary" : "soft"
                            Accessible.checkable: true
                            Accessible.checked: current
                            onClicked: Look.settings.mode = mode
                        }
                    }
                }

                SectionTitle {
                    topPadding: 8
                    text: qsTr("Sources")
                }

                Muted {
                    width: choices.width
                    text: qsTr("The CachyOS and Arch repositories are always on.")
                    wrapMode: Text.WordWrap
                }

                Option {
                    title: qsTr("Flatpak")
                    description: qsTr("Sandboxed apps from Flathub.")
                    active: Backend.flatpakEnabled
                    onToggled: Backend.flatpakEnabled = !Backend.flatpakEnabled
                }

                Option {
                    title: qsTr("AppImage")
                    description: qsTr("Apps you downloaded as one file. Not checked or sandboxed.")
                    active: Backend.appImagesEnabled
                    onToggled: Backend.appImagesEnabled = !Backend.appImagesEnabled
                }

                Option {
                    title: qsTr("Arch User Repository (AUR)")
                    description: qsTr("Community packages, built on your computer. Not checked, and can run any code.")
                    active: Backend.aurEnabled
                    onToggled: Backend.aurEnabled = !Backend.aurEnabled
                }

                Option {
                    title: qsTr("Git projects")
                    description: qsTr("Apps from GitHub, Codeberg and GitLab. Nobody checks them for you.")
                    active: Backend.gitEnabled
                    onToggled: Backend.gitEnabled = !Backend.gitEnabled
                }

                Option {
                    title: qsTr("Python packages (experimental)")
                    description: qsTr("See, update and remove what pip, pipx and uv installed.")
                    active: Backend.pythonEnabled
                    onToggled: Backend.pythonEnabled = !Backend.pythonEnabled
                }

                SectionTitle {
                    topPadding: 8
                    text: qsTr("Safety")
                }

                Option {
                    title: qsTr("Scan for malware before installing")
                    description: qsTr("ClamAV checks AUR, project and AppImage files. Takes up to a minute and 1.5 GB of memory.")
                    warning: Backend.scannerAvailable || !Backend.scanFiles ? "" : qsTr("ClamAV is not installed yet. You can install it under Settings.")
                    active: Backend.scanFiles
                    onToggled: Backend.scanFiles = !Backend.scanFiles
                }
            }
        }

        PillButton {
            id: start
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            tone: "primary"
            text: qsTr("Get started")
            onClicked: root.close()
        }
    }
}
