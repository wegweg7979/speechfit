import QtQuick

// One preset. Clicking it applies the preset to the live chain (the ctl script
// rewrites the filter-chain config and restarts PipeWire, so it is audible at
// once); when no chain is installed it is simply stored for the next `on`.
Item {
    id: row

    property string name: ""
    property string summary: ""
    property bool current: false
    property bool busy: false

    signal picked()

    implicitHeight: 36

    Rectangle {
        anchors.fill: parent
        radius: Math.min(4, theme.radius)
        color: row.current ? theme.darkBackground
                           : (area.containsMouse ? theme.darkerBackground : "transparent")
        border.width: 1
        border.color: row.current ? theme.accent : theme.lighterBackground
    }

    Text {
        id: nameText
        anchors.left: parent.left
        anchors.leftMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        width: 76
        text: row.name
        font.family: theme.fontFamily
        font.pixelSize: 12
        font.bold: true
        color: row.current ? theme.accent : theme.brightForeground
    }

    Text {
        anchors.left: nameText.right
        anchors.right: mark.left
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        text: row.summary
        font.family: theme.fontFamily
        font.pixelSize: 11
        color: theme.muted
        elide: Text.ElideRight
    }

    Text {
        id: mark
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        text: row.current ? "●" : "○"
        font.pixelSize: 10
        color: row.current ? theme.accent : theme.lighterBackground
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        enabled: !row.busy
        cursorShape: row.busy ? Qt.ArrowCursor : Qt.PointingHandCursor
        onClicked: row.picked()
    }
}
