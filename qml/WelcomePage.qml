pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The settings one step at a time, on the first start. It stands where the pages are and leaves
// the sidebar and the title bar in view, so that every choice shows at once in the app itself.
Item {
    id: root

    property int step: 0
    readonly property bool last: step === steps.count - 1
    readonly property Flickable scroller: view
    readonly property int columnWidth: Math.min(view.width - 2 * Look.pagePadding, 928) // three themes side by side

    signal finished

    function start(): void {
        step = 0;
        next.forceActiveFocus(Qt.OtherFocusReason);
    }

    onStepChanged: view.contentY = 0

    ListModel {
        id: steps
        ListElement { label: qsTr("Colours") }
        ListElement { label: qsTr("Window") }
        ListElement { label: qsTr("Sources") }
        ListElement { label: qsTr("Safety") }
        ListElement { label: qsTr("Tags") }
        ListElement { label: qsTr("Tips") }
    }

    component Intro: Column {
        id: intro

        required property string title
        required property string description

        width: root.columnWidth
        spacing: 8

        Heading {
            width: intro.width
            text: intro.title
            font.pixelSize: Look.fontHero
            wrapMode: Text.WordWrap
        }

        Muted {
            width: Math.min(intro.width, 640)
            text: intro.description
            font.pixelSize: Look.fontLead
            lineHeight: 1.3
            wrapMode: Text.WordWrap
        }
    }

    component Tip: Item {
        id: tip

        required property string title
        required property string description
        required property string glyph

        width: root.columnWidth
        height: tipTexts.height

        Rectangle {
            id: tile
            width: 40
            height: 40
            radius: Look.radiusSmall
            color: Look.accentSoft

            Glyph {
                anchors.centerIn: tile
                path: tip.glyph
                color: Look.accent
            }
        }

        Column {
            id: tipTexts
            x: 56
            width: Math.min(tip.width - 56, 640)
            spacing: 4

            PlainText {
                width: tipTexts.width
                text: tip.title
                font.pixelSize: Look.fontTitle
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }

            Muted {
                width: tipTexts.width
                text: tip.description
                font.pixelSize: Look.fontBody
                lineHeight: 1.25
                wrapMode: Text.WordWrap
            }
        }
    }

    Row {
        id: progress
        x: Look.pagePadding
        y: 18
        width: root.columnWidth
        spacing: 8

        Repeater {
            model: steps

            AbstractButton {
                id: stepButton

                required property int index
                required property string label
                readonly property bool current: root.step === index

                width: (progress.width - progress.spacing * (steps.count - 1)) / steps.count
                height: 34
                text: label
                Accessible.role: Accessible.PageTab
                Accessible.checkable: true
                Accessible.checked: current
                onClicked: root.step = index

                contentItem: PlainText {
                    text: stepButton.text
                    color: stepButton.current || stepButton.hovered ? Look.text : Look.textMuted
                    font.pixelSize: Look.fontLabel
                    font.weight: stepButton.current ? Font.DemiBold : Font.Normal
                    font.underline: stepButton.visualFocus
                    verticalAlignment: Text.AlignTop
                    elide: Text.ElideRight
                }

                background: Item {
                    Rectangle {
                        anchors.bottom: parent.bottom
                        width: parent.width
                        height: 4
                        radius: 2
                        color: stepButton.index <= root.step ? Look.accent : Look.border

                        Behavior on color {
                            ColorAnimation { duration: 160 }
                        }
                    }
                }

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }
            }
        }
    }

    ScrollPage {
        id: view
        anchors.top: progress.bottom
        anchors.topMargin: 8
        anchors.bottom: footer.top
        width: root.width
        clip: true

        Intro {
            visible: root.step === 0
            title: qsTr("Welcome to Forklift")
            description: qsTr("Set it up the way you like, one step at a time. Every choice works right away, and all of them are in Settings if you change your mind. First, pick your colours.")
        }

        SettingsAppearance {
            visible: root.step === 0
            width: root.columnWidth
            part: "colours"
        }

        Intro {
            visible: root.step === 1
            title: qsTr("Fit it to your desktop")
            description: qsTr("Forklift draws its own title bar in the colours you just picked. If you would rather have it look like your other windows, change that here.")
        }

        SettingsAppearance {
            visible: root.step === 1
            width: root.columnWidth
            part: "window"
        }

        Intro {
            visible: root.step === 2
            title: qsTr("Choose where apps come from")
            description: qsTr("The CachyOS and Arch repositories are always on, and often they are all you need. For more apps, Flatpak is the simplest to add. What you turn on gets its own tab in the sidebar.")
        }

        SettingsSources {
            visible: root.step === 2
            width: root.columnWidth
            title: ""
        }

        Intro {
            visible: root.step === 3
            title: qsTr("Stay safe, download faster")
            description: qsTr("The scan matters if you turned on the AUR, AppImage or Git, where nobody checks the apps for you. Packages from the repositories are signed by CachyOS and Arch.")
        }

        SettingsSafety {
            visible: root.step === 3
            width: root.columnWidth
        }

        SettingsMirrors {
            visible: root.step === 3
            width: root.columnWidth
        }

        Intro {
            visible: root.step === 4
            title: qsTr("Sort apps your own way")
            description: qsTr("Give your apps tags to find them again, for example everything you need for work. Start with one of these, or make up your own.")
        }

        WelcomeTags {
            visible: root.step === 4
            width: root.columnWidth
        }

        Intro {
            visible: root.step === 5
            title: qsTr("Good to know")
            description: qsTr("A few things that are easy to miss.")
        }

        Column {
            visible: root.step === 5
            spacing: 24

            Tip {
                title: qsTr("Nothing changes until you press Apply")
                description: qsTr("Install and Remove put an app on a list first. A bar at the bottom shows what is waiting, so you can collect several apps and do them all at once.")
                glyph: "M4 6h16M4 12h10M4 18h6M15 17l2.5 2.5L22 15"
            }

            Tip {
                title: qsTr("You decide what gets updated")
                description: qsTr("The Updates tab lists everything that has a new version. Untick what should wait. Python packages and Git projects start unticked.")
                glyph: "M12 4v11M7 11l5 5l5-5M5 20h14"
            }

            Tip {
                title: qsTr("Tag several apps at once")
                description: qsTr("Tick them on the Installed page and choose Edit tags. For a single app, the same button is on its own page. Then filter the Installed page by tag.")
                glyph: "M4 4h8l8.500 8.500-8 8L4 12zM8 8h.01"
            }

            Tip {
                title: qsTr("Search from anywhere")
                description: qsTr("Press Ctrl+K and start typing.")
                glyph: "M10.500 4a6.500 6.500 0 1 0 0 13a6.500 6.500 0 0 0 0-13zM15.500 15.500L20.500 20.500"
            }

            Tip {
                title: qsTr("Come back any time")
                description: qsTr("All of these choices are in Settings, and so is this walkthrough.")
                glyph: "M4 7h9M17 7h3M4 17h3M11 17h9M15 4.500v5M9 14.500v5"
            }
        }
    }

    Item {
        id: footer
        anchors.bottom: parent.bottom
        width: root.width
        height: 72

        Rectangle {
            width: footer.width
            height: 1
            color: Look.border
        }

        PillButton {
            x: Look.pagePadding
            anchors.verticalCenter: footer.verticalCenter
            visible: !root.last
            tone: "soft"
            text: qsTr("Skip setup")
            onClicked: root.finished()
        }

        Row {
            x: Look.pagePadding + root.columnWidth - width
            anchors.verticalCenter: footer.verticalCenter
            spacing: 10

            PillButton {
                visible: root.step > 0
                tone: "soft"
                text: qsTr("Back")
                onClicked: --root.step
            }

            PillButton {
                id: next
                text: root.last ? qsTr("Start using Forklift") : qsTr("Next")
                onClicked: {
                    if (root.last)
                        root.finished();
                    else
                        ++root.step;
                }
            }
        }
    }
}
