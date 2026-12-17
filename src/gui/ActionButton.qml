import QtQuick

// The one button shape this app uses: compact, flat, same look as the footer
// buttons in hurusat/flexeq/huruverb (22 px, radius 3, accent fill for primary).
Item {
    id: button

    property string label: ""
    property bool primary: false
    property bool enabledFlag: true
    signal clicked()

    implicitWidth: caption.implicitWidth + 22
    implicitHeight: 22
    opacity: enabledFlag ? 1 : 0.45

    Rectangle {
        anchors.fill: parent
        radius: 3
        color: !button.enabledFlag ? theme.darkBackground
             : button.primary
               ? theme.accent
               : (area.containsMouse ? theme.lighterBackground : theme.darkBackground)
        border.width: (!button.enabledFlag || !button.primary) ? 1 : 0
        border.color: theme.lighterBackground

        Text {
            id: caption
            anchors.centerIn: parent
            text: button.label
            font.family: theme.fontFamily
            font.pixelSize: 11
            color: !button.enabledFlag ? theme.muted
                 : button.primary ? theme.darkBackground : theme.foreground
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
