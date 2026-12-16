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

    implicitWidth: 34 + 6 + caption.implicitWidth + 6
    implicitHeight: 22
    opacity: enabledFlag ? 1 : 0.4

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Rectangle {
            id: pill
            anchors.verticalCenter: parent.verticalCenter
            width: 34
            height: 20
            radius: 10
            color: toggle.checked ? theme.accent : theme.darkBackground
            border.width: 1
            border.color: toggle.checked ? theme.accent : theme.lighterBackground

            Rectangle {
                width: 12
                height: 12
                radius: 6
                y: 3
                x: toggle.checked ? parent.width - width - 3 : 3
                color: toggle.checked ? theme.darkerBackground : theme.muted
            }
        }

        Text {
            id: caption
            anchors.verticalCenter: parent.verticalCenter
            text: toggle.label
            font.family: theme.fontFamily
            font.pixelSize: 11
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
