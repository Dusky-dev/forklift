pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What an operation will change, for the user to confirm. While it runs the window stays out of the
// way: TransactionBar tells how it goes and opens it again.
Dialog {
    id: root

    readonly property Transaction tx: Backend.transaction
    readonly property int phase: tx.state
    readonly property bool hasPlanError: tx.planError.length > 0
    readonly property bool reviewing: phase === Transaction.Confirm || tx.replanning
    readonly property bool replacing: tx.replacements.length > 0
    readonly property bool removes: tx.kind === Transaction.Remove || tx.kind === Transaction.RemoveFile || tx.kind === Transaction.FlatpakRemove
        || tx.kind === Transaction.PythonRemove
        || (tx.kind === Transaction.FlatpakApply && !Backend.pendingFlatpak.some(app => !app.removal))
    /// pacman accepts an update notice by itself, so an upgrade waits until it can be read here
    readonly property bool upgrade: tx.kind === Transaction.Upgrade
    readonly property bool awaitsNotice: upgrade && Backend.updateNotice.checking
    readonly property bool failedSilently: phase === Transaction.Finished && !tx.success && tx.failureReason.length === 0
    /// Something in what was built is for the user to decide on.
    readonly property bool stopped: tx.scanHits.length > 0 || tx.unseenScripts.length > 0
    /// The window was put away. It comes back by itself for what only the user can decide.
    property bool hidden: false
    property bool showLog: false
    readonly property bool logShown: phase === Transaction.Running || showLog || failedSilently
    readonly property real windowWidth: Overlay.overlay?.width ?? 760
    readonly property real windowHeight: Overlay.overlay?.height ?? 520

    function reopen() {
        showLog = true
        hidden = false
    }

    Connections {
        target: root.tx
        function onStateChanged() {
            if (root.phase === Transaction.Running) {
                root.hidden = true
            } else if (root.phase !== Transaction.Finished) {
                root.hidden = false
                root.showLog = false
            } else if (root.stopped) {
                root.hidden = false  // install it anyway?
            }
        }
    }

    visible: phase !== Transaction.Idle && !hidden
    onVisibleChanged: if (visible) body.forceActiveFocus()
    // hiding the log would take the keyboard along
    onLogShownChanged: if (visible && !logShown) body.forceActiveFocus()
    closePolicy: Popup.NoAutoClose
    // output has long lines, and a list only needs some more room in a large window
    maxWidth: phase === Transaction.Idle ? 640 : Math.max(640, logShown ? windowWidth * 0.75 : Math.min(860, windowWidth * 0.5))

    contentItem: Column {
        id: body
        spacing: 16
        focus: true

        // Esc leaves the dialog where a button does so without harm: it cancels before the
        // start and closes the result. A running transaction goes on, only the window is put away.
        Keys.onEscapePressed: {
            if (root.phase === Transaction.Planning || root.phase === Transaction.Confirm) {
                root.tx.cancel()
            } else if (root.phase === Transaction.Finished) {
                root.tx.dismiss()
            } else {
                root.hidden = true
            }
        }

        CopyLine {
            id: heading
            width: body.width
            text: root.tx.title
            font.pixelSize: Look.fontHeading
            font.weight: Font.Bold
        }

        Row {
            id: planning
            visible: root.phase === Transaction.Planning && !root.tx.replanning
            spacing: 12

            BusyIndicator {
                width: 28
                height: 28
                running: planning.visible
            }

            Muted {
                anchors.verticalCenter: planning.verticalCenter
                text: qsTr("Working out what will change…")
                font.pixelSize: Look.fontBody
            }
        }

        // Keep removals visible even when an add-on changes the plan below the fold.
        ScrollView {
            id: warning
            visible: root.reviewing && root.replacing
            width: body.width
            height: Math.min(contentHeight, 100)
            contentWidth: availableWidth
            clip: true

            Notice {
                width: warning.availableWidth
                tone: Notice.Danger
                text: qsTr("Conflicting packages to remove: %1").arg(root.tx.replacements.join(", "))
            }
        }

        ScrollView {
            id: preview
            visible: root.reviewing
            width: body.width
            height: Math.min(contentHeight, Math.max(100, root.windowHeight
                - 200 - (warning.visible ? warning.height + body.spacing : 0)))
            contentWidth: availableWidth
            clip: true

            Confirmation { width: preview.availableWidth }
        }

        component Fold: AbstractButton {
            id: fold
            required property string countText
            implicitHeight: 32
            checkable: true
            checked: true
            Accessible.description: countText
            background: Rectangle {
                radius: Look.radiusSmall
                color: fold.hovered ? Look.surfaceAlt : "transparent"
                border.color: fold.visualFocus ? Look.accent : "transparent"
            }
            contentItem: Item {
                Glyph {
                    // Keep the software renderer from painting shapes past the scroll clip.
                    layer.enabled: GraphicsInfo.api === GraphicsInfo.Software
                    size: 16
                    anchors.verticalCenter: parent.verticalCenter
                    path: fold.checked ? "M6 9l6 6 6-6" : "M9 6l6 6-6 6"
                    color: Look.textMuted
                }
                SectionTitle {
                    x: 24
                    width: Math.max(0, total.x - 32)
                    anchors.verticalCenter: parent.verticalCenter
                    text: fold.text
                    elide: Text.ElideRight
                }
                Muted {
                    id: total
                    anchors.right: parent.right
                    anchors.rightMargin: Look.gutter
                    anchors.verticalCenter: parent.verticalCenter
                    text: fold.countText
                }
            }
        }

        component Confirmation: Column {
            id: confirm
            spacing: 12

            Connections {
                target: root
                function onOpened() {
                    extras.checked = changes.checked = true
                }
            }

            Fold {
                id: extras
                width: confirm.width
                visible: extraList.count > 0
                text: qsTr("Optional add-ons")
                countText: qsTr("%1 of %2 selected").arg(root.tx.selectedOptionals.length).arg(extraList.count)
            }

            ListView {
                id: extraList
                visible: extras.visible && extras.checked
                width: confirm.width
                height: Math.min(contentHeight, Math.max(168, root.windowHeight * 0.25))
                clip: true
                model: root.tx.optionals
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}

                delegate: AbstractButton {
                    id: choice
                    required property addon modelData
                    readonly property bool selected: root.tx.selectedOptionals.includes(modelData.name)
                    width: ListView.view.width - Look.gutter
                    height: 56
                    enabled: !root.tx.replanning
                    Accessible.role: Accessible.CheckBox
                    Accessible.name: modelData.name
                    Accessible.description: modelData.description
                    Accessible.checkable: true
                    Accessible.checked: selected
                    onClicked: root.tx.toggleOptional(modelData.name)
                    background: Rectangle {
                        radius: Look.radiusSmall
                        color: choice.hovered ? Look.surfaceAlt : "transparent"
                        border.color: choice.visualFocus ? Look.accent : "transparent"
                    }
                    contentItem: Item {
                        SelectToggle {
                            layer.enabled: GraphicsInfo.api === GraphicsInfo.Software
                            anchors.verticalCenter: parent.verticalCenter
                            selected: choice.selected
                            itemName: choice.modelData.name
                            enabled: false
                            Accessible.ignored: true
                        }
                        Column {
                            id: caption
                            x: 36
                            width: parent.width - x - 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 3
                            Row {
                                spacing: 8
                                PlainText {
                                    width: Math.min(implicitWidth, Math.max(0, caption.width - (badge.visible ? badge.width + 8 : 0)))
                                    text: choice.modelData.name
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                }
                                Pill {
                                    id: badge
                                    visible: choice.modelData.recommended
                                    text: qsTr("Recommended")
                                    color: Look.accentSoft
                                    ink: Look.accent
                                }
                            }
                            Muted {
                                id: details
                                width: parent.width
                                visible: text.length > 0
                                text: choice.modelData.description
                                elide: Text.ElideRight
                            }
                        }
                    }
                    ToolTip {
                        visible: choice.hovered && details.truncated
                        delay: 600
                        width: choice.width
                        contentItem: PlainText {
                            color: Look.text
                            text: choice.modelData.description
                            wrapMode: Text.Wrap
                        }
                        background: Rectangle { color: Look.surfaceAlt; radius: Look.radiusSmall }
                    }
                }
            }

            SecondCopyNotice {
                width: confirm.width
            }

            Flickable {
                visible: root.hasPlanError
                width: confirm.width
                height: Math.min(planError.implicitHeight, 220)
                contentHeight: planError.implicitHeight
                clip: true
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ScrollBar {}

                CopyText {
                    id: planError
                    width: confirm.width - Look.gutter
                    text: root.tx.planError
                    color: Look.danger
                }
            }

            CopyText {
                visible: !root.hasPlanError
                width: confirm.width
                text: root.awaitsNotice ? qsTr("Looking for an update notice…") : root.tx.summary
                color: Look.textMuted
            }

            Column {
                visible: root.upgrade && !root.hasPlanError
                width: confirm.width
                spacing: 12

                UpdateNoticeBox {
                    width: confirm.width
                    maxHeight: 260
                }

                Notice {
                    visible: !root.awaitsNotice && Backend.updateNotice.failed
                    width: confirm.width
                    text: qsTr("The update notices could not be checked. If CachyOS published one, it will only appear in the details of this update.")
                }
            }

            Fold {
                id: changes
                width: confirm.width
                visible: root.tx.planCount > 0
                text: qsTr("Package changes")
                countText: root.tx.replanning ? qsTr("Updating…") : "" + root.tx.planCount
            }

            ListView {
                visible: changes.visible && changes.checked
                width: confirm.width
                height: Math.min(contentHeight, Math.max(224, root.windowHeight * 0.45))
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.tx.plan

                ScrollBar.vertical: ScrollBar {}

                delegate: Item {
                    id: planRow

                    required property planEntry modelData

                    width: ListView.view.width
                    height: 32

                    Pill {
                        id: action
                        anchors.verticalCenter: parent.verticalCenter
                        text: planRow.modelData.removing ? (root.tx.replacements.includes(planRow.modelData.name) ? qsTr("Replaced") : qsTr("Remove"))
                            : planRow.modelData.installed ? qsTr("Update") : qsTr("Install")
                        ink: planRow.modelData.removing ? Look.danger : Look.accent
                        color: planRow.modelData.removing ? Look.dangerSoft : Look.accentSoft
                    }
                    CopyLine {
                        anchors.left: action.right
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.right: planVersion.left
                        anchors.rightMargin: 12
                        text: planRow.modelData.name
                        font.weight: planRow.modelData.requested ? Font.DemiBold : Font.Normal
                    }

                    CopyLine {
                        id: planVersion
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.right: planRow.right
                        anchors.rightMargin: 14
                        text: planRow.modelData.version
                        muted: true
                    }
                }
            }
        }

        Column {
            id: progressArea
            visible: root.phase === Transaction.Running || root.phase === Transaction.Finished
            width: body.width
            spacing: 12

            RunningLine {
                id: progress
                visible: root.phase === Transaction.Running
                width: progressArea.width
            }

            CopyText {
                id: result
                visible: root.phase === Transaction.Finished
                width: progressArea.width
                text: root.tx.success ? (root.tx.remark.length > 0 ? qsTr("Done, but not with everything.") : qsTr("Done."))
                    : root.tx.failureReason.length > 0 ? root.tx.failureReason : qsTr("The operation did not complete.")
                color: root.tx.success ? Look.accent : Look.danger
                font.pixelSize: Look.fontTitle
                font.weight: Font.DemiBold
            }

            Rectangle {
                id: script
                visible: root.phase === Transaction.Finished && root.tx.unseenText.length > 0
                width: progressArea.width
                height: Math.min(scriptText.implicitHeight + 24, root.windowHeight * (root.logShown ? 0.2 : 0.45))
                radius: Look.radiusSmall
                color: Look.window
                border.width: 1
                border.color: Look.border

                Flickable {
                    anchors.fill: parent
                    anchors.margins: 12
                    contentHeight: scriptText.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ScrollBar {}

                    CopyText {
                        id: scriptText
                        width: script.width - 24 - Look.gutter
                        text: root.tx.unseenText
                        font.family: "monospace"
                    }
                }
            }

            CopyText {
                id: remark
                visible: root.phase === Transaction.Finished && root.tx.remark.length > 0
                width: progressArea.width
                text: qsTr("Skipped:") + "\n" + root.tx.remark
            }

            SecondCopyNotice {
                id: copies
                visible: root.phase === Transaction.Finished && root.tx.success && Backend.secondCopies.length > 0
                width: progressArea.width
            }

            Muted {
                id: lastLine
                visible: root.phase === Transaction.Running
                width: progressArea.width
                text: root.tx.lastLine
                elide: Text.ElideRight
            }

            LogView {
                id: logView
                // open by default only when the log is the sole explanation of a failure
                visible: root.logShown
                source: root.tx
                width: progressArea.width
                height: Math.max(120, Math.min(root.windowHeight * 0.6, root.windowHeight - 80 - 2 * root.padding - logView.others))

                /// what is above and below it
                readonly property real others: heading.height + buttons.height + 2 * body.spacing + progressArea.spacing
                    + (progress.visible ? progress.height + lastLine.height + progressArea.spacing : 0)
                    + (result.visible ? result.height : 0)
                    + (script.visible ? script.height + progressArea.spacing : 0)
                    + (remark.visible ? remark.height + progressArea.spacing : 0)
                    + (copies.visible ? copies.height + progressArea.spacing : 0)
            }
        }

        Row {
            id: buttons
            anchors.right: body.right
            spacing: 10

            PillButton {
                visible: root.phase === Transaction.Finished && !root.failedSilently
                tone: "soft"
                text: root.showLog ? qsTr("Hide details") : qsTr("Show details")
                onClicked: root.showLog = !root.showLog
            }

            PillButton {
                visible: root.logShown && !logView.empty
                tone: "soft"
                text: qsTr("Copy log")
                onClicked: root.tx.copyLog()
            }

            PillButton {
                visible: root.phase === Transaction.Planning || root.phase === Transaction.Confirm || root.tx.cancellable
                tone: "soft"
                text: root.phase !== Transaction.Running ? qsTr("Cancel")
                    : root.tx.kind === Transaction.AurInstall ? qsTr("Stop build") : qsTr("Stop")
                onClicked: root.tx.cancel()
            }

            PillButton {
                visible: root.phase === Transaction.Running
                text: qsTr("Hide")
                onClicked: root.hidden = true
            }

            PillButton {
                visible: root.reviewing && !root.hasPlanError
                tone: root.removes || root.replacing ? "danger" : "primary"
                text: root.tx.confirmLabel
                enabled: !root.awaitsNotice && !root.tx.replanning
                onClicked: root.tx.confirm()
            }

            PillButton {
                visible: root.phase === Transaction.Finished && root.stopped
                tone: "danger"
                text: qsTr("Install anyway")
                onClicked: root.tx.installAnyway()
            }

            PillButton {
                visible: root.phase === Transaction.Finished
                text: qsTr("Close")
                onClicked: root.tx.dismiss()
            }
        }
    }
}
