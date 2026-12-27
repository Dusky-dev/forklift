pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The review of AUR packages that are to be updated or installed, one after the other. Accepting the
// last one hands them to the transaction, whose window takes the place of this one.
Dialog {
    id: root

    /// There is a review, which may be put away.
    readonly property bool active: items.length > 0
    property bool hidden: false
    property bool updates: false
    property list<aurPackage> items
    readonly property AurDetailsPage page: loader.item as AurDetailsPage
    /// the package that is waiting to be read
    readonly property string subject: page?.item.name ?? ""

    readonly property real windowHeight: Overlay.overlay?.height ?? 600

    signal openPackage(string name)

    function start(packages: list<aurPackage>, areUpdates: bool): void {
        end()
        updates = areUpdates
        hidden = false
        items = packages
    }

    function end(): void {
        items = []
    }

    Connections {
        target: Backend.transaction
        // until then it can be cancelled, which leads back to the review
        function onStateChanged() {
            if (Backend.transaction.state === Transaction.Running && Backend.transaction.kind === Transaction.AurInstall) {
                root.end()
            }
        }
    }

    visible: active && !hidden && Backend.transaction.state === Transaction.Idle
    onVisibleChanged: if (visible) body.forceActiveFocus()
    closePolicy: Popup.NoAutoClose
    maxWidth: 960

    contentItem: Item {
        id: body
        focus: true
        implicitHeight: root.windowHeight - 80 - 2 * root.padding

        // what was read so far stays, a bar leads back to it
        Keys.onEscapePressed: root.hidden = true
        Keys.onPressed: event => {
            const view = root.page
            const step = event.key === Qt.Key_PageDown ? view.height - 60 : event.key === Qt.Key_PageUp ? 60 - view.height
                : event.key === Qt.Key_Down ? 60 : event.key === Qt.Key_Up ? -60 : 0
            if (step !== 0) {
                view.contentY = Math.max(0, Math.min(view.contentY + step, view.contentHeight - view.height))
                event.accepted = true
            }
        }

        Heading {
            id: heading
            anchors.left: body.left
            anchors.right: hide.left
            anchors.rightMargin: 16
            text: root.page === null || !root.page.queued ? (root.updates ? qsTr("Review the update") : qsTr("Review the package"))
                : (root.updates ? qsTr("Review update %1 of %2") : qsTr("Review package %1 of %2")).arg(root.page.position + 1).arg(root.page.queue.length)
            elide: Text.ElideRight
        }

        PillButton {
            id: hide
            anchors.right: body.right
            anchors.verticalCenter: heading.verticalCenter
            size: "small"
            tone: "soft"
            text: qsTr("Hide")
            onClicked: root.hidden = true
        }

        Loader {
            id: loader
            // a size of its own is what the page takes over, which one from anchors is not
            y: heading.height + 18
            width: body.width
            height: line.y - y
            clip: true
            active: root.active
            sourceComponent: AurDetailsPage {
                item: root.items[0]
                queue: root.items
                updates: root.updates
                inDialog: true
                confirmIn: confirmation
                onBack: root.end()
                onOpenPackage: name => {
                    root.hidden = true
                    root.openPackage(name)
                }
            }
        }

        Rectangle {
            id: line
            anchors.bottom: footer.top
            anchors.bottomMargin: 14
            width: body.width
            height: 1
            color: Look.border
        }

        // the confirmation of the page
        Item {
            id: footer
            anchors.bottom: body.bottom
            width: body.width
            height: Math.max(confirmation.height, cancel.height)

            Item {
                id: confirmation
                width: footer.width
                height: childrenRect.height
            }

            PillButton {
                id: cancel
                anchors.right: footer.right
                anchors.bottom: footer.bottom
                size: "large"
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.end()
            }
        }
    }
}
