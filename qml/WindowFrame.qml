pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

// What the window manager draws around other windows: a title bar, edges to resize the window
// by and an outline. The window manager still does the moving and resizing, so snapping and
// tiling keep working.
//
// Lives beside the window's content and above its dialogs, which cover the content while they
// are open: the window can still be moved, minimised and closed then.
Item {
    id: root

    required property ApplicationWindow window

    readonly property int titleBarHeight: visible && window.visibility !== Window.FullScreen ? 32 : 0
    /// a maximised or fullscreen window has no edges to drag
    readonly property bool framed: window.visibility === Window.Windowed

    readonly property int gripSize: 5
    readonly property int cornerLength: 16

    visible: Look.ownTitleBar
    parent: window.Overlay.overlay.parent
    anchors.fill: parent
    // the overlay that holds the dialogs is at 1000001
    z: 1000002

    /// The edges that a press at this point resizes: both near a corner.
    function edgesAt(x: real, y: real): int {
        const left = x < gripSize, right = x >= width - gripSize;
        const top = y < gripSize, bottom = y >= height - gripSize;
        let edges = 0;
        if (left || (top || bottom) && x < cornerLength)
            edges |= Qt.LeftEdge;
        else if (right || (top || bottom) && x >= width - cornerLength)
            edges |= Qt.RightEdge;
        if (top || (left || right) && y < cornerLength)
            edges |= Qt.TopEdge;
        else if (bottom || (left || right) && y >= height - cornerLength)
            edges |= Qt.BottomEdge;
        return edges;
    }

    function cursorFor(edges: int): int {
        switch (edges) {
        case Qt.TopEdge | Qt.LeftEdge:
        case Qt.BottomEdge | Qt.RightEdge:
            return Qt.SizeFDiagCursor;
        case Qt.TopEdge | Qt.RightEdge:
        case Qt.BottomEdge | Qt.LeftEdge:
            return Qt.SizeBDiagCursor;
        case Qt.LeftEdge:
        case Qt.RightEdge:
            return Qt.SizeHorCursor;
        default:
            return Qt.SizeVerCursor;
        }
    }

    function toggleMaximized(): void {
        if (window.visibility === Window.Maximized)
            window.showNormal();
        else
            window.showMaximized();
    }

    FrameEffects {
        id: effects
        window: root.window
        shadow: root.visible && root.framed
        cornerRadius: Look.cornerRadius(root.window.visibility)
    }

    component Grip: MouseArea {
        visible: root.framed
        hoverEnabled: true
        cursorShape: root.cursorFor(root.edgesAt(x + mouseX, y + mouseY))
        onPressed: mouse => root.window.startSystemResize(root.edgesAt(x + mouse.x, y + mouse.y))
    }

    Rectangle {
        id: titleBar
        width: root.width
        height: root.titleBarHeight
        visible: height > 0
        // nothing is painted below this one, so a theme's see-through sidebar colour is made solid
        color: Look.translucentAtStartup ? Look.sidebar.alpha(Look.sidebar.a * Look.backgroundOpacity)
            : Qt.tint(Look.window, Look.sidebar)
        topLeftRadius: Look.cornerRadius(root.window.visibility)
        topRightRadius: topLeftRadius

        // Under the buttons, so that a press on one of them is never a drag. Hides what is below.
        Item {
            id: handle
            objectName: "titleBarHandle"
            anchors.fill: titleBar

            // Started by movement, not by the press, which could be half of a double-click.
            DragHandler {
                target: null
                onActiveChanged: if (active) root.window.startSystemMove()
            }

            TapHandler {
                onDoubleTapped: root.toggleMaximized()
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onPressed: mouse => {
                    effects.showWindowMenu(Qt.point(mouse.x, mouse.y));
                    // the release may go to the menu, so do not wait for it
                    mouse.accepted = false;
                }
            }
        }

        PlainText {
            anchors.centerIn: titleBar
            width: Math.min(implicitWidth, titleBar.width - 2 * (buttons.width + 12))
            text: root.window.title
            color: root.window.active ? Look.text : Look.textMuted
            font.pixelSize: Look.fontLabel
            elide: Text.ElideRight
        }

        Row {
            id: buttons
            readonly property color ink: root.window.active ? Look.text : Look.textMuted
            anchors.right: titleBar.right
            anchors.rightMargin: 4

            TitleBarButton {
                objectName: "minimizeButton"
                height: titleBar.height
                ink: buttons.ink
                text: qsTr("Minimize")
                glyph: "M5.5 9.5 12 16l6.5-6.5"
                onClicked: root.window.showMinimized()
            }

            TitleBarButton {
                readonly property bool restores: root.window.visibility === Window.Maximized
                objectName: "maximizeButton"
                height: titleBar.height
                ink: buttons.ink
                text: restores ? qsTr("Restore") : qsTr("Maximize")
                glyph: restores ? "M5.5 12 12 5.5l6.5 6.5-6.5 6.5z" : "M5.5 14.5 12 8l6.5 6.5"
                onClicked: root.toggleMaximized()
            }

            TitleBarButton {
                objectName: "closeButton"
                height: titleBar.height
                ink: buttons.ink
                closes: true
                text: qsTr("Close")
                glyph: "M6.5 6.5l11 11M17.5 6.5l-11 11"
                onClicked: root.window.close()
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: root.framed
        color: "transparent"
        radius: Look.cornerRadius(root.window.visibility)
        border.width: 1
        border.color: Look.border
    }

    Grip {
        width: root.width
        height: root.gripSize
    }
    Grip {
        y: root.height - height
        width: root.width
        height: root.gripSize
    }
    Grip {
        width: root.gripSize
        height: root.height
    }
    Grip {
        x: root.width - width
        width: root.gripSize
        height: root.height
    }
}
