import QtQuick
import CachyOS.PackageInstaller

// Tells how the operation goes whose window is put away, or which review waits for the user.
ActionBar {
    id: root

    /// An AUR review that was put away, or an empty text.
    property string waitingReview
    /// More steps follow, so a result that worked out needs no reading.
    property bool goesOn: false

    readonly property Transaction tx: Backend.transaction
    readonly property bool running: tx.state === Transaction.Running
    readonly property bool finished: tx.state === Transaction.Finished
    readonly property bool failed: finished && !tx.success

    signal open
    signal openReview

    ink: failed ? Look.danger : Look.accent
    busy: running
    text: running ? tx.title
        : failed ? qsTr("Failed: %1").arg(tx.title)
        : finished ? qsTr("Done: %1").arg(tx.title) : qsTr("Your review is needed")
    names: running ? (tx.lastLine.length > 0 && !tx.lastLine.startsWith("$ ") ? tx.lastLine : qsTr("Starting…"))
        : failed ? (tx.failureReason.length > 0 ? tx.failureReason.replace(/\s*\n\s*/g, " ") : tx.lastLine)
        : finished && tx.remark.length > 0 ? qsTr("Skipped %1").arg(tx.remark.replace(/\s*\n\s*/g, " "))
        : finished ? (Backend.secondCopies.length > 0 ? qsTr("There is another copy in your home folder. The details say where.") : "")
        : waitingReview

    // A result that needs no answer goes by itself, and lets the next step begin.
    Timer {
        interval: root.goesOn ? 400 : 8000
        running: root.visible && root.finished && root.tx.success && (root.goesOn || (Backend.secondCopies.length === 0 && root.tx.remark.length === 0))
        onTriggered: root.tx.dismiss()
    }

    PillButton {
        visible: root.running || root.finished
        tone: "soft"
        size: "small"
        text: qsTr("Show details")
        onClicked: root.open()
    }

    PillButton {
        visible: root.finished
        size: "small"
        text: qsTr("Close")
        onClicked: root.tx.dismiss()
    }

    PillButton {
        visible: !root.running && !root.finished
        size: "small"
        text: qsTr("Review")
        onClicked: root.openReview()
    }
}
