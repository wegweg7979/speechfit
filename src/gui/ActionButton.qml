import QtQuick

// The one button shape this app uses. Drawn here rather than taken from a
// Controls style: the accent-filled primary action has to look the same on any
// Qt Quick Controls style the desktop happens to select.
Item {
    id: button

    property string label: ""
    property bool primary: false
    property bool enabledFlag: true
    signal clicked()

    implicitWidth: caption.implicitWidth + 30
    implicitHeight: 30
    opacity: enabledFlag ? 1 : 0.4

    Rectangle {
        anchors.fill: parent
        radius: Math.min(4, theme.radius)
        color: !button.enabledFlag ? "transparent"
             : button.primary
               ? (area.containsMouse ? Qt.lighter(theme.accent, 1.12) : theme.accent)
               : (area.containsMouse ? theme.lighterBackground : theme.darkBackground)
        border.width: button.primary ? 0 : 1
        border.color: theme.lighterBackground

        Text {
            id: caption
            anchors.centerIn: parent
            text: button.label
            font.family: theme.fontFamily
            font.pixelSize: 12
            font.bold: button.primary
            color: button.primary ? theme.darkerBackground
                                  : (button.enabledFlag ? theme.foreground : theme.muted)
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        enabled: button.enabledFlag
        cursorShape: button.enabledFlag ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: button.clicked()
    }
}
