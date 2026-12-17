import QtQuick
import QtQuick.Layouts

// One chain status row: the output chain (every app's audio, or the hururack
// slot) or the microphone chain. Compact card in the same language as the
// huruverb band strip; the chain buttons live in the footer bar.
Rectangle {
    id: tile

    property string title: ""
    property string subtitle: ""
    property bool installed: false
    property bool routed: false
    property bool showRoute: false
    property bool busy: false
    property string detail: ""

    radius: 4
    color: theme.darkBackground
    implicitHeight: 68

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

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 10
        anchors.topMargin: 6
        anchors.bottomMargin: 6
        spacing: 2

        RowLayout {
            Layout.fillWidth: true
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
}
