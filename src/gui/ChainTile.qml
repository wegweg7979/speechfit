import QtQuick
import QtQuick.Layouts

// One chain: the output chain (every app's audio) or the microphone one. The
// state word and the dot are the same two facts the CLI prints -- the config
// file exists, and (for the output) the default sink actually points at it.
Rectangle {
    id: tile

    property string title: ""
    property string subtitle: ""
    property bool installed: false
    property bool routed: false
    property bool showRoute: false
    property bool busy: false
    property string detail: ""

    signal toggled()
    signal routeToggled()

    radius: Math.min(6, theme.radius)
    color: theme.darkBackground
    border.width: 1
    border.color: tile.installed ? theme.accent : theme.lighterBackground
    implicitHeight: 132

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                width: 8
                height: 8
                radius: 4
                color: tile.busy ? theme.yellow
                     : tile.installed ? (tile.routed || !tile.showRoute ? theme.green : theme.accent)
                                      : theme.muted
            }

            Text {
                text: tile.title
                font.family: theme.fontFamily
                font.pixelSize: 14
                font.bold: true
                color: theme.brightForeground
            }

            Item { Layout.fillWidth: true }

            Text {
                text: tile.busy ? qsTr("working…") : (tile.installed ? qsTr("on") : qsTr("off"))
                font.family: theme.fontFamily
                font.pixelSize: 11
                font.bold: tile.installed
                color: tile.installed ? theme.green : theme.muted
            }
        }

        Text {
            Layout.fillWidth: true
            text: tile.subtitle
            font.family: theme.fontFamily
            font.pixelSize: 11
            color: theme.muted
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            text: tile.detail
            font.family: theme.fontFamily
            font.pixelSize: 10
            color: tile.installed ? theme.foreground : theme.muted
            elide: Text.ElideMiddle
        }

        Item { Layout.fillHeight: true }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            ActionButton {
                label: tile.installed ? qsTr("Remove") : qsTr("Enable")
                primary: !tile.installed
                enabledFlag: !tile.busy
                onClicked: tile.toggled()
            }

            ActionButton {
                visible: tile.showRoute
                label: tile.routed ? qsTr("To hardware") : qsTr("Route through")
                enabledFlag: !tile.busy && tile.installed
                onClicked: tile.routeToggled()
            }

            Item { Layout.fillWidth: true }
        }
    }
}
