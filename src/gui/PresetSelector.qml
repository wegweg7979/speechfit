import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The preset menu: compact box (same height as the other plugin windows'
// footer controls) showing the current preset name + summary, dropping the
// list of all presets. Same PresetRow as the rest of the app.
Item {
    id: selector

    property var presets: []
    property string current: ""
    property bool presetSelector: true

    signal picked(string name)

    implicitWidth: 420
    implicitHeight: 26

    function summaryOf(name) {
        for (var i = 0; i < presets.length; i++)
            if (presets[i].name === name)
                return presets[i].summary
        return ""
    }

    Rectangle {
        id: box
        anchors.fill: parent
        radius: 3
        color: popup.opened ? theme.darkBackground : theme.lighterBackground
        border.width: 1
        border.color: popup.opened ? theme.accent : "transparent"

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            spacing: 8

            Text {
                text: selector.current
                font.family: theme.fontFamily
                font.pixelSize: 11
                font.bold: true
                color: theme.accent
            }

            Text {
                text: selector.summaryOf(selector.current)
                font.family: theme.fontFamily
                font.pixelSize: 10
                color: theme.muted
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: popup.opened ? "▴" : "▾"
                font.family: theme.fontFamily
                font.pixelSize: 10
                color: area.containsMouse ? theme.brightForeground : theme.muted
            }
        }

        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            enabled: !ctl.busy
            cursorShape: ctl.busy ? Qt.ArrowCursor : Qt.PointingHandCursor
            onClicked: {
                if (popup.opened)
                    popup.close()
                else
                    popup.open()
            }
        }
    }

    Popup {
        id: popup
        x: 0
        y: box.height + 4
        width: Math.max(box.width, 520)
        padding: 6
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            color: theme.darkBackground
            border.width: 1
            border.color: theme.lighterBackground
            radius: 4
        }

        contentItem: ColumnLayout {
            spacing: 2

            Repeater {
                model: selector.presets

                PresetRow {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 508
                    name: modelData.name
                    summary: modelData.summary
                    current: modelData.name === selector.current
                    busy: ctl.busy
                    onPicked: {
                        popup.close()
                        selector.picked(modelData.name)
                    }
                }
            }
        }
    }
}
