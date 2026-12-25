import QtQuick

// A part of the settings, with its title and what acts on all of it.
Column {
    property alias title: heading.text
    property alias actions: actionRow.data

    spacing: 10

    Row {
        visible: heading.text.length > 0 || actionRow.width > 0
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
