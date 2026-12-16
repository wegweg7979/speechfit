import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The preset menu: one compact box showing the selected preset (name + summary)
// that drops a list of all presets. Same PresetRow as the rest of the app, so a
// click behaves exactly like the old always-visible list did.
Item {
    id: selector

    property var presets: []
    property string current: ""
    property bool presetSelector: true

    signal picked(string name)

    implicitWidth: 420
    implicitHeight: 32

    function summaryOf(name) {
        for (var i = 0; i < presets.length; i++)
            if (presets[i].name === name)
                return presets[i].summary
        return ""
    }

    Rectangle {
        id: box
        anchors.fill: parent
        radius: Math.min(4, theme.radius)
        color: area.containsMouse ? theme.lighterBackground : theme.darkBackground
        border.width: 1
        border.color: popup.opened ? theme.accent : theme.lighterBackground

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 8

            Text {
                text: selector.current
                font.family: theme.fontFamily
                font.pixelSize: 12
                font.bold: true
                color: theme.accent
            }

            Text {
                text: selector.summaryOf(selector.current)
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.muted
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: popup.opened ? "▴" : "▾"
                font.family: theme.fontFamily
                font.pixelSize: 11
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
            color: theme.background
            border.width: 1
            border.color: theme.lighterBackground
            radius: Math.min(6, theme.radius)
        }

        contentItem: ColumnLayout {
            spacing: 4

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
