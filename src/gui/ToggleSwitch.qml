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

    implicitWidth: 28 + 5 + caption.implicitWidth + 4
    implicitHeight: 20
    opacity: enabledFlag ? 1 : 0.4

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 5

        Rectangle {
            id: pill
            anchors.verticalCenter: parent.verticalCenter
            width: 28
            height: 16
            radius: 8
            color: toggle.checked ? theme.accent : theme.darkBackground
            border.width: 1
            border.color: toggle.checked ? theme.accent : theme.lighterBackground

            Rectangle {
                width: 10
                height: 10
                radius: 5
                y: 2
                x: toggle.checked ? parent.width - width - 3 : 3
                color: toggle.checked ? theme.darkerBackground : theme.muted
            }
        }

        Text {
            id: caption
            anchors.verticalCenter: parent.verticalCenter
            text: toggle.label
            font.family: theme.fontFamily
            font.pixelSize: 10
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
