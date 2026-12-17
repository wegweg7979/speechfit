import QtQuick
import QtQuick.Layouts

// One chain row: the output chain (every app's audio, or the hururack slot) or
// the microphone chain. Compact card in the same language as the huruverb band
// strip: dark panel, radius 4, no heavy border, accent state strip on the left.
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

    radius: 4
    color: theme.darkBackground
    implicitHeight: 92

    Rectangle {
        width: 3
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        radius: 2
        color: tile.busy ? theme.yellow
             : tile.installed ? (tile.routed || !tile.showRoute ? theme.green : theme.accent)
                              : theme.lighterBackground
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 10
        anchors.topMargin: 7
        anchors.bottomMargin: 7
        spacing: 10

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            RowLayout {
                spacing: 6
                Text {
                    text: tile.title
                    font.family: theme.fontFamily
                    font.pixelSize: 12
                    font.bold: true
                    color: theme.brightForeground
                }
                Text {
                    text: tile.busy ? qsTr("…") : (tile.installed ? qsTr("on") : qsTr("off"))
                    font.family: theme.fontFamily
                    font.pixelSize: 11
                    color: tile.installed ? theme.green : theme.muted
                }
                Item { Layout.fillWidth: true }
            }

            Text {
                Layout.fillWidth: true
                text: tile.subtitle
                font.family: theme.fontFamily
                font.pixelSize: 10
                color: theme.muted
                elide: Text.ElideRight
            }

            Text {
                Layout.fillWidth: true
                text: tile.detail
                font.family: theme.fontFamily
                font.pixelSize: 10
                color: tile.installed ? theme.foreground : theme.muted
                elide: Text.ElideMiddle
            }
        }

        ColumnLayout {
            spacing: 4
            ActionButton {
                Layout.alignment: Qt.AlignRight
                label: tile.installed ? qsTr("Remove") : qsTr("Enable")
                primary: !tile.installed
                enabledFlag: !tile.busy
                onClicked: tile.toggled()
            }
            ActionButton {
                Layout.alignment: Qt.AlignRight
                visible: tile.showRoute
                label: tile.routed ? qsTr("To hardware") : qsTr("Route through")
                enabledFlag: !tile.busy && tile.installed
                onClicked: tile.routeToggled()
            }
            Item { Layout.fillHeight: true }
        }
    }
}
