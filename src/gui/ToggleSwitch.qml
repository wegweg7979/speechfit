import QtQuick

// A labelled on/off switch: everything the user preset can disable (the gate,
// the de-esser, the release tail) is one of these rather than a magic off value
// typed into a number field.
Item {
    id: toggle

    property bool checked: false
    property string label: ""
    property bool enabledFlag: true
    property bool editable: true

    signal toggled(bool checked)

    implicitWidth: 36 + 6 + caption.implicitWidth + 6
    implicitHeight: 24
    opacity: enabledFlag ? 1 : 0.4

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Rectangle {
            id: pill
            anchors.verticalCenter: parent.verticalCenter
            width: 36
            height: 22
            radius: 11
            color: toggle.checked ? theme.accent : theme.darkBackground
            border.width: 1
            border.color: toggle.checked ? theme.accent : theme.lighterBackground

            Rectangle {
                width: 14
                height: 14
                radius: 7
                y: 4
                x: toggle.checked ? parent.width - width - 3 : 3
                color: toggle.checked ? theme.darkerBackground : theme.muted
            }
        }

        Text {
            id: caption
            anchors.verticalCenter: parent.verticalCenter
            text: toggle.label
            font.family: theme.fontFamily
            font.pixelSize: 12
            color: toggle.checked ? theme.brightForeground : theme.muted
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: toggle.enabledFlag && toggle.editable
        cursorShape: (toggle.enabledFlag && toggle.editable) ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: {
            toggle.checked = !toggle.checked
            toggle.toggled(toggle.checked)
        }
    }
}
