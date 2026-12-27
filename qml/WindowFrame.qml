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

    // a theme's bar keeps its height, unless the buttons of the decoration need more
    readonly property int titleBarHeight: !visible || window.visibility === Window.FullScreen ? 0
        : !system.decorated ? 32
        : Math.max(system.follow ? 0 : 32, Math.ceil(system.implicitHeight))
    /// a maximised or fullscreen window has no edges to drag
    readonly property bool framed: window.visibility === Window.Windowed

    readonly property int gripSize: 5
    readonly property int cornerLength: 16

    visible: Look.ownTitleBar
    parent: window.Overlay.overlay.parent
    anchors.fill: parent
    // the overlay that holds the dialogs is at 1000001
    z: 1000002

    // Only the bar and the edges take the mouse. A wheel event in the middle of the window would
    // reach this first, and a modal dialog drops those that are for something outside of it.
    readonly property QtObject nowhere: QtObject {
        function contains(point: point): bool { return false; }
    }
    containmentMask: nowhere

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

    /// One of the app's own buttons, by its letter in KWin.
    component WindowButton: TitleBarButton {
        required property string modelData
        readonly property bool restores: root.window.visibility === Window.Maximized

        height: titleBar.height
        ink: titleBar.ink
        backdrop: closes ? (system.follow ? system.warningColor : Look.danger) : titleBar.ink
        hoveredInk: system.follow ? system.barColor : Look.sidebar
        closes: modelData === "X"
        objectName: modelData === "I" ? "minimizeButton" : closes ? "closeButton" : "maximizeButton"
        text: modelData === "I" ? qsTr("Minimize") : closes ? qsTr("Close") : restores ? qsTr("Restore") : qsTr("Maximize")
        glyph: modelData === "I" ? "M5.5 9.5 12 16l6.5-6.5"
            : closes ? "M6.5 6.5l11 11M17.5 6.5l-11 11"
            : restores ? "M5.5 12 12 5.5l6.5 6.5-6.5 6.5z" : "M5.5 14.5 12 8l6.5 6.5"
        onClicked: modelData === "I" ? root.window.showMinimized() : closes ? root.window.close() : root.toggleMaximized()
    }

    component Grip: MouseArea {
        visible: root.framed
        hoverEnabled: true
        cursorShape: root.cursorFor(root.edgesAt(x + mouseX, y + mouseY))
        onPressed: mouse => root.window.startSystemResize(root.edgesAt(x + mouse.x, y + mouse.y))
    }

    Rectangle {
        id: titleBar
        readonly property color ink: system.follow ? system.textColor : root.window.active ? Look.text : Look.textMuted
        width: root.width
        height: root.titleBarHeight
        visible: height > 0
        // nothing is painted below this one, so a theme's see-through sidebar colour is made solid
        color: system.follow ? system.barColor
            : Look.translucentAtStartup ? Look.sidebar.alpha(Look.sidebar.a * Look.backgroundOpacity)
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

        // On Plasma this has the buttons of the window decoration. With the setting for it,
        // it also covers the bar with the one of the system.
        SystemTitleBar {
            id: system
            objectName: "systemTitleBar"
            anchors.fill: titleBar
            wanted: root.visible
            follow: Look.settings.titleBarFollowsSystem
            themeBar: Qt.tint(Look.window, Look.sidebar)
            themeText: Look.text
            themeInactiveText: Look.textMuted
            themeWarning: Look.danger
            active: root.window.active
            maximized: root.window.visibility === Window.Maximized
            onMinimizeRequested: root.window.showMinimized()
            onMaximizeToggleRequested: root.toggleMaximized()
            onCloseRequested: root.window.close()
            onDecorationChanged: Look.decorationRadius = cornerRadius
        }
        Connections {
            target: Look.systemPalette
            function onPaletteChanged(): void { system.reloadColors() }
        }

        PlainText {
            // centred in the window, so what one side takes is kept free on the other too
            readonly property real side: system.decorated ? Math.max(system.leftSpace, system.rightSpace)
                : Math.max(leftButtons.width, rightButtons.width) + 4
            anchors.centerIn: titleBar
            width: Math.min(implicitWidth, titleBar.width - 2 * (side + 12))
            text: root.window.title
            color: titleBar.ink
            font.pixelSize: Look.fontLabel
            elide: Text.ElideRight
        }

        Row {
            id: leftButtons
            x: 4
            visible: !system.decorated
            Repeater {
                model: Array.from(system.leftOrder)
                WindowButton {}
            }
        }
        Row {
            id: rightButtons
            anchors.right: titleBar.right
            anchors.rightMargin: 4
            visible: !system.decorated
            Repeater {
                model: Array.from(system.rightOrder)
                WindowButton {}
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: root.framed
        containmentMask: root.nowhere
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
