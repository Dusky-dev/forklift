pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

ScrollPage {
    id: root

    inset: Look.pagePadding - 6

    /// which part of the settings is shown
    property string category: "appearance"

    /// Shows the switches for the AUR and Flatpak.
    function revealSources(): void {
        category = "sources";
    }

    onCategoryChanged: contentY = 0

    component Section: Column {
        property alias title: heading.text
        property alias actions: actionRow.data

        width: root.width - 2 * Look.pagePadding
        spacing: 10

        Row {
            spacing: 12

            SectionTitle {
                id: heading
                anchors.verticalCenter: parent.verticalCenter
            }

            Row {
                id: actionRow
            }
        }
    }

    Heading {
        text: qsTr("Settings")
    }

    Row {
        spacing: 8

        Repeater {
            model: ListModel {
                ListElement { name: "appearance"; label: qsTr("Appearance") }
                ListElement { name: "sources"; label: qsTr("Sources") }
                ListElement { name: "tags"; label: qsTr("Tags") }
                ListElement { name: "safety"; label: qsTr("Safety") }
                ListElement { name: "mirrors"; label: qsTr("Mirrors") }
            }

            Chip {
                required property string name
                required property string label

                text: label
                current: root.category === name
                Accessible.checkable: true
                Accessible.checked: current
                onClicked: root.category = name
            }
        }
    }

    Section {
        id: appearance
        visible: root.category === "appearance"
        width: Math.min(root.width - 2 * Look.pagePadding, 914)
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

        ToggleCard {
            width: appearance.width
            title: qsTr("System title bar")
            description: qsTr("Use the title bar of your desktop instead of the one that follows the theme of this app.")
            warning: active === Look.ownTitleBar ? qsTr("Restart the app to change the title bar.") : ""
            active: Look.settings.systemTitleBar
            onToggled: Look.settings.systemTitleBar = !active
        }

        ToggleCard {
            width: appearance.width
            title: qsTr("Follow system appearance")
            description: qsTr("Give the title bar of this app the colours of your desktop instead of the theme. On Plasma, the window buttons are those of your window decoration either way.")
            enabled: Look.ownTitleBar
            opacity: enabled ? 1 : 0.5
            active: Look.settings.titleBarFollowsSystem
            onToggled: Look.settings.titleBarFollowsSystem = !active
        }

        ToggleCard {
            width: appearance.width
            title: qsTr("Transparent background")
            description: qsTr("Show the desktop through the window and sidebar. Your compositor controls the blur.")
            warning: active && !Look.translucentAtStartup ? qsTr("Restart the app to enable transparency.") : ""
            active: Look.settings.translucent
            onToggled: Look.settings.translucent = !active
        }

        SettingCard {
            id: opacityCard
            width: appearance.width
            title: qsTr("Background opacity")
            description: qsTr("Drag the slider or enter a percentage. Lower values show more of the desktop.")
            enabled: Look.settings.translucent
            opacity: enabled ? 1 : 0.5

            Row {
                spacing: 12

                Slider {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(220, opacityCard.width * 0.3)
                    from: percent.from
                    to: percent.to
                    stepSize: 1
                    snapMode: Slider.SnapAlways
                    value: Look.opacityPercent
                    onMoved: Look.settings.backgroundOpacity = value / 100
                    Accessible.name: opacityCard.title
                    palette.window: Look.accent
                    palette.light: Look.accentHover
                    palette.dark: Look.accent
                    palette.highlight: Look.text
                    palette.mid: Look.border
                    palette.midlight: Look.surfaceAlt
                }

                SpinBox {
                    id: percent
                    anchors.verticalCenter: parent.verticalCenter
                    width: 68
                    height: 36
                    rightPadding: 22
                    editable: true
                    live: true
                    from: Look.minimumOpacity
                    to: 100
                    value: Look.opacityPercent
                    onValueChanged: if (value !== Look.opacityPercent) Look.settings.backgroundOpacity = value / 100
                    Accessible.name: qsTr("Background opacity in percent")
                    font.pixelSize: Look.fontBody
                    palette.text: Look.text
                    palette.highlight: Look.accent
                    palette.highlightedText: Look.accentInk
                    // Allow out-of-range input so the spin box can clamp it on commit.
                    validator: IntValidator { bottom: 0; top: 999; locale: percent.locale.name }
                    up.indicator: Item {}
                    down.indicator: Item {}
                    // the style puts its own menu on the number's field
                    Component.onCompleted: contentItem.ContextMenu.menu = percentMenu.createObject(contentItem, {editor: contentItem})

                    Component {
                        id: percentMenu
                        TextMenu {}
                    }

                    background: Rectangle {
                        color: Look.surface
                        radius: Look.radiusSmall
                        border.width: 1
                        border.color: percent.activeFocus ? Look.accent : Look.border

                        Muted {
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            text: "%"
                        }
                    }
                }
            }
        }
    }

    Section {
        id: colours
        visible: root.category === "appearance"
        title: qsTr("Colours")
        actions: PillButton {
            size: "small"
            tone: "soft"
            text: qsTr("Reload themes")
            onClicked: Look.reloadThemes()
        }

        Notice {
            width: colours.width
            tone: Notice.Warning
            text: Look.catalog.diagnostics
        }

        Flow {
            id: themeFlow
            width: colours.width
            spacing: 14

            Repeater {
                model: Look.catalog.entries

                AbstractButton {
                    id: card

                    required property themeEntry modelData
                    readonly property bool current: Look.theme.themeId === modelData.themeId
                    readonly property string description: Look.themeHint(modelData)

                    width: Math.max(220, Math.min(300, (themeFlow.width - 14) / 2))
                    height: 196
                    text: Look.themeName(modelData)
                    Accessible.description: description
                    Accessible.checkable: true
                    Accessible.checked: current
                    onClicked: Look.settings.theme = modelData.themeId

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }

                    background: Card {
                        hovered: card.hovered
                        focused: card.current || card.visualFocus
                    }

                    contentItem: Item {
                        id: cardContent

                        ThemePreview {
                            id: preview
                            x: 12
                            y: 12
                            width: cardContent.width - 24
                            entry: card.modelData
                        }

                        PlainText {
                            x: 14
                            width: cardContent.width - 28
                            anchors.top: preview.bottom
                            anchors.topMargin: 10
                            text: card.text
                            elide: Text.ElideRight
                            font.pixelSize: Look.fontLead
                            font.weight: Font.DemiBold
                        }

                        Muted {
                            x: 14
                            width: cardContent.width - 28
                            anchors.bottom: cardContent.bottom
                            anchors.bottomMargin: 12
                            text: card.description
                            font.pixelSize: Look.fontSmall
                            elide: Text.ElideRight
                        }
                    }
                }
            }
        }
    }

    Section {
        id: sources
        visible: root.category === "sources"
        width: appearance.width

        ToggleCard {
            width: sources.width
            title: qsTr("Arch User Repository (AUR)")
            description: qsTr("Build recipes written by the community. They are not reviewed by CachyOS, are built on your machine and can run any code while doing so, so read the PKGBUILD before installing.")
            warning: Backend.paruAvailable ? "" : qsTr("Building AUR packages needs “paru”, which is not installed. You can still search and review packages.")
            active: Backend.aurEnabled
            onToggled: Backend.aurEnabled = !Backend.aurEnabled
        }

        ToggleCard {
            width: sources.width
            title: qsTr("Flatpak")
            description: qsTr("Sandboxed apps from Flathub and other Flatpak remotes. They are packaged by their developers or the Flathub community, not by CachyOS, and bring their own libraries.")
            warning: Backend.flatpakEnabled && !Backend.flatpak.loading && !Backend.flatpak.available
                ? qsTr("Flatpak is not installed. You can install it from the Flatpak page.") : ""
            active: Backend.flatpakEnabled
            onToggled: Backend.flatpakEnabled = !Backend.flatpakEnabled
        }

        ToggleCard {
            width: sources.width
            title: qsTr("AppImage")
            description: qsTr("Single-file apps that you downloaded yourself. They get a menu entry and an icon. They are not checked or sandboxed, and they are not updated for you.")
            active: Backend.appImagesEnabled
            onToggled: Backend.appImagesEnabled = !Backend.appImagesEnabled
        }

        ToggleCard {
            width: sources.width
            title: qsTr("Git projects")
            description: qsTr("Apps from the release pages of projects on GitHub, Codeberg and GitLab, and news about their releases. Nobody checks them for you. The sites are asked about the projects you add, a few times a day at most.")
            active: Backend.gitEnabled
            onToggled: Backend.gitEnabled = !Backend.gitEnabled
        }

        ToggleCard {
            width: sources.width
            title: qsTr("Cloned folders")
            description: qsTr("Clone the source code of projects into your folders, and look there for new commits to pull. Turned off, Forklift leaves those folders alone and no longer lists them. Nothing in them is changed or removed.")
            enabled: Backend.gitEnabled
            opacity: enabled ? 1 : 0.5
            active: Backend.clones.tracking
            onToggled: Backend.clones.tracking = !active
        }

        ToggleCard {
            width: sources.width
            title: qsTr("Python packages (experimental)")
            description: qsTr("Shows what pip, pipx and uv installed, where each package came from and whether anything still needs it. You can remove and update packages, and install apps with uv. The package index is asked for new versions of them, once an hour at most.")
            active: Backend.pythonEnabled
            onToggled: Backend.pythonEnabled = !Backend.pythonEnabled
        }
    }

    TagSettings {
        visible: root.category === "tags"
        width: appearance.width
        onEdit: name => tagEditor.edit(name)
    }

    TagEditor {
        id: tagEditor
    }

    Section {
        id: safety
        visible: root.category === "safety"
        width: appearance.width

        ToggleCard {
            width: safety.width
            title: qsTr("Scan for malware before installing")
            description: qsTr("ClamAV looks through packages, programs and AppImages from the AUR and from projects once they are built or downloaded. You decide what happens when it finds something. It takes up to a minute and about 1.5 GB of memory each time. YARA rules of your own go into %1.").arg("~/.config/Forklift/scan-rules")
            warning: Backend.scannerAvailable || !Backend.scanFiles ? "" : qsTr("ClamAV is not installed, so nothing is scanned.")
            active: Backend.scanFiles
            onToggled: Backend.scanFiles = !Backend.scanFiles
        }

        PillButton {
            visible: Backend.scanFiles && !Backend.scannerAvailable
            tone: "soft"
            text: qsTr("Install ClamAV")
            onClicked: Backend.install("clamav")
        }
    }

    Section {
        id: mirrors
        visible: root.category === "mirrors"
        width: appearance.width

        SettingCard {
            width: mirrors.width
            title: qsTr("Rank the mirrors by speed")
            description: qsTr("Packages are downloaded from the first mirror that answers. Ranking measures the Arch and CachyOS mirrors from your connection and rewrites the mirror lists to prefer the fast ones. Worth doing when downloads are slow or fail.")
            warning: Backend.canRateMirrors ? "" : qsTr("Ranking needs the “cachyos-rate-mirrors” package, which is not installed.")

            PillButton {
                tone: "soft"
                text: Backend.canRateMirrors ? qsTr("Rank mirrors") : qsTr("Install cachyos-rate-mirrors")
                onClicked: Backend.canRateMirrors ? Backend.rateMirrors() : Backend.install("cachyos-rate-mirrors")
            }
        }
    }
}
