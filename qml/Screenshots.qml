pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

// The screenshots of an app: its own, or else what was found for it elsewhere
Column {
    id: root

    /// of the package itself
    property list<string> own
    /// the package, its name and its web page, to look for screenshots when it has none
    property string lookFor
    property string title
    property string lookAt

    // `revision` only makes the binding look again when something arrived
    function more(on: bool, revision: int): var {
        return Backend.findScreenshots(root.lookFor, root.title, root.lookAt, true, revision)
    }

    readonly property var elsewhere: own.length === 0 && lookFor.length > 0
        ? more(Backend.moreScreenshots, Backend.screenshotRevision) : ({})

    visible: strip.count > 0
    spacing: 6

    ScreenshotStrip {
        id: strip
        width: root.width
        model: root.own.length > 0 ? root.own : (root.elsewhere.urls ?? [])
    }

    Muted {
        visible: root.own.length === 0
        text: root.elsewhere.from ?? ""
        font.pixelSize: Look.fontSmall
    }
}
