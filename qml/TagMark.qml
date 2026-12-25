import QtQuick

// What stands for a tag: its icon in its colour, or a dot when it has none.
Item {
    id: root

    /// one of `names`; anything else shows the dot
    property string icon
    property color color: Look.text
    property real size: 14
    property real dotSize: 8

    readonly property string path: paths[icon] ?? ""
    /// The icons a tag can have.
    readonly property list<string> names: Object.keys(paths)
    readonly property var paths: ({
        "star": "M12 3.5l2.6 5.3 5.9.9-4.3 4.1 1 5.8-5.2-2.7-5.2 2.7 1-5.8-4.3-4.1 5.9-.9z",
        "heart": "M12 20C7 16.500 3.5 13.2 3.5 9.3a4.3 4.3 0 0 1 8.500-1.1 4.3 4.3 0 0 1 8.500 1.1c0 3.9-3.5 7.2-8.500 10.7z",
        "bookmark": "M6.5 3.5h11v17L12 16.500l-5.5 4z",
        "work": "M3.5 8h17v11.500h-17zM8.500 8V5h7v3M3.5 13h17",
        "home": "M4 11l8-7 8 7M6 9.500V20h12V9.500M10 20v-5h4v5",
        "code": "M8.500 7l-5 5 5 5M15.500 7l5 5-5 5",
        "terminal": "M4 6.500l5.500 5.500L4 17.500M12 18h8",
        "tools": "M14.500 6.500a4 4 0 0 0 5 5L11 20a2.1 2.1 0 0 1-3-3l8.500-8.500M14.500 6.500a4 4 0 0 1 4-3l-2 2.500 2.500 2.500 2.500-2a4 4 0 0 1-2 3.500",
        "game": "M7 7.500h10a4.500 4.500 0 0 1 0 9c-2 0-2.500-2-5-2s-3 2-5 2a4.500 4.500 0 0 1 0-9zM8 10v4M6 12h4M16 11h.01M18 13h.01",
        "music": "M9 18V5.500l11-2V16M9 18a3 2.500 0 1 1-6 0 3 2.500 0 0 1 6 0zM20 16a3 2.500 0 1 1-6 0 3 2.500 0 0 1 6 0z",
        "video": "M3.5 6h12v12h-12zM15.500 10.500L20.500 7.500v9l-5-3",
        "image": "M4 5h16v14H4zM4 16l5-5 5 5 2.500-2.500L20 17M15.500 9h.01",
        "brush": "M20 4l-9 9M11 13c-1.500-1-4-.5-4.500 2S5 19 3.500 19.500c3 1.500 8 .5 8.500-3 .1-1.500-.2-2.700-1-3.500z",
        "book": "M12 6.500C10 5 7 4.500 4 5v13.500c3-.5 6 0 8 1.500 2-1.500 5-2 8-1.500V5c-3-.5-6 0-8 1.500zM12 6.500V20",
        "chat": "M4 5h16v11H10l-6 4.500z",
        "globe": "M12 3.500a8.500 8.500 0 1 0 0 17 8.500 8.500 0 0 0 0-17zM3.500 12h17M12 3.500c-5 5-5 12 0 17 5-5 5-12 0-17",
        "lock": "M5.500 11h13v9.500h-13zM8 11V8a4 4 0 0 1 8 0v3",
        "flask": "M9 3.500h6M10 3.500v6L5 18.500a1.400 1.400 0 0 0 1.200 2h11.600a1.400 1.400 0 0 0 1.200-2L14 9.500v-6M7.500 14.500h9"
    })

    implicitWidth: size
    implicitHeight: size

    Rectangle {
        visible: root.path.length === 0
        anchors.centerIn: parent
        width: root.dotSize
        height: root.dotSize
        radius: width / 2
        color: root.color
    }

    Glyph {
        visible: root.path.length > 0
        anchors.centerIn: parent
        size: root.size
        strokeWidth: 2.2
        path: root.path
        color: root.color
    }
}
