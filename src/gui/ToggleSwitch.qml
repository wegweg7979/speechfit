import QtQuick

// A labelled on/off switch: everything the user preset can disable (the gate,
// the de-esser, the release tail) is one of these rather than a magic off value
// typed into a number field. Compact pill so it sits level with the section
// headers like the other plugin windows.
Item {
    id: toggle

    property bool checked: false
    property string label: ""
    property bool enabledFlag: true
    property bool editable: true

    signal toggled(bool checked)

    implicitWidth: 32 + 6 + caption.implicitWidth + 4
    implicitHeight: 22
    opacity: enabledFlag ? 1 : 0.4

    Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Rectangle {
            id: pill
            anchors.verticalCenter: parent.verticalCenter
            width: 32
            height: 16
            radius: 8
            color: toggle.checked ? theme.accent : theme.darkerBackground
            border.width: 1
            border.color: toggle.checked ? theme.accent : theme.lighterBackground

            Rectangle {
                width: 10
                height: 10
                radius: 5
                y: 3
                x: toggle.checked ? parent.width - width - 3 : 3
                color: toggle.checked ? theme.darkBackground : theme.muted
            }
        }

        Text {
            id: caption
            anchors.verticalCenter: parent.verticalCenter
            text: toggle.label
            font.family: theme.fontFamily
            font.pixelSize: 11
            color: toggle.checked ? theme.foreground : theme.muted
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
