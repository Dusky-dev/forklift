pragma ComponentBehavior: Bound
import QtQuick

Column {
    id: root

    required property string iconName
    required property string title
    required property string summary
    required property string source
    required property string byline
    property string unavailable
    /// a web page about the package: the title opens it, and so does `linkText` next to the byline
    property string link
    property string linkText
    property alias status: statusText.text
    /// of the package itself
    property list<string> screenshots
    /// the package and its web page, to look for screenshots elsewhere when it has none
    property string lookFor
    property string lookAt
    property string description
    /// Smaller, and without a way back, for a dialog.
    property bool compact: false
    default property alias actions: actionColumn.data

    signal back

    spacing: 22

    Row {
        visible: !root.compact
        spacing: 14

        PillButton {
            id: backButton
            tone: "soft"
            size: "small"
            text: qsTr("‹  Back")
            onClicked: root.back()
        }

        CopyLine {
            id: statusText
            visible: text.length > 0
            anchors.verticalCenter: backButton.verticalCenter
            muted: true
        }
    }

    CopyLine {
        visible: text.length > 0
        text: root.unavailable
        font.pixelSize: Look.fontTitle
        muted: true
    }

    Item {
        id: head
        visible: root.unavailable.length === 0
        width: root.width
        implicitHeight: Math.max(icon.height + 8, texts.implicitHeight, actionColumn.implicitHeight)

        AppIcon {
            id: icon
            anchors.verticalCenter: head.verticalCenter
            pkgName: root.iconName
            size: root.compact ? 64 : 104
        }

        Column {
            id: texts
            anchors.left: icon.right
            anchors.leftMargin: 22
            anchors.right: actionColumn.left
            anchors.rightMargin: 16
            anchors.verticalCenter: head.verticalCenter
            spacing: 6

            CopyLine {
                // only as wide as the name, so the space next to it is not part of the link
                width: Math.min(implicitWidth, texts.width)
                text: root.title
                font.pixelSize: root.compact ? Look.fontHeading : Look.fontHero
                font.weight: Font.Bold
                font.underline: pageLink.valid && titleHover.hovered
                cursorShape: pageLink.valid ? Qt.PointingHandCursor : Qt.IBeamCursor
                // the link below decides what may be opened
                onTapped: if (pageLink.valid) pageLink.click()

                // the keyboard reaches the same page through the link below
                HoverHandler {
                    id: titleHover
                    enabled: pageLink.valid
                }
            }

            CopyText {
                width: texts.width
                text: root.summary
                font.pixelSize: Look.fontLead
                muted: true
            }

            Row {
                spacing: 8

                SourceBadge {
                    id: badge
                    source: root.source
                }

                CopyLine {
                    anchors.verticalCenter: badge.verticalCenter
                    text: root.byline
                    muted: true
                }

                WebLink {
                    id: pageLink
                    anchors.verticalCenter: badge.verticalCenter
                    url: root.link
                    text: root.linkText
                }
            }
        }

        Column {
            id: actionColumn
            anchors.right: head.right
            anchors.verticalCenter: head.verticalCenter
            spacing: 8
        }
    }

    Screenshots {
        width: root.width
        own: root.screenshots
        title: root.title
        lookFor: root.unavailable.length === 0 ? root.lookFor : ""
        lookAt: root.lookAt
    }

    CopyText {
        visible: head.visible && root.description.length > 0
        width: Math.min(root.width, Look.textMaxWidth)
        text: "<style>p, li { line-height: 130% } a { color: " + Look.accent + " }</style>" + (root.description.startsWith("<") ? root.description : "<p>" + root.description + "</p>")
        textFormat: TextEdit.RichText
        font.pixelSize: Look.fontLead
        Accessible.name: getText(0, length)
    }
}
