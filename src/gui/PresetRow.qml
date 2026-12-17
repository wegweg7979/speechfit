import QtQuick

// One preset in the dropdown list: compact row, accent filled when current.
Item {
    id: row

    property string name: ""
    property string summary: ""
    property bool current: false
    property bool busy: false

    signal picked()

    implicitHeight: 28

    Rectangle {
        anchors.fill: parent
        radius: 2
        color: row.current ? theme.accent
                           : (area.containsMouse ? theme.lighterBackground : "transparent")
    }

    Text {
        id: nameText
        anchors.left: parent.left
        anchors.leftMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        width: 84
        text: row.name
        font.family: theme.fontFamily
        font.pixelSize: 11
        font.bold: row.current
        color: row.current ? theme.darkBackground : theme.brightForeground
        elide: Text.ElideRight
    }

    Text {
        anchors.left: nameText.right
        anchors.right: parent.right
        anchors.rightMargin: 8
        anchors.verticalCenter: parent.verticalCenter
        text: row.summary
        font.family: theme.fontFamily
        font.pixelSize: 10
        color: row.current ? theme.darkBackground : theme.muted
        elide: Text.ElideRight
        opacity: row.current ? 0.75 : 1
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
