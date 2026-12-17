import QtQuick

// One row of a meter: a horizontal bar whose value is a dB figure, optionally
// with a tick at the threshold (or ceiling) it is working against, and a second
// ghost tick for a peak that would otherwise be gone before the next repaint.
//
// Levels run -60..0 dBFS with 0 at the right edge; reductions run 0..-24 dB with
// the max reduction at the right edge, which is the way a gain-reduction meter
// reads: further right, more work being done.
Item {
    id: bar

    property string label: ""
    property double value: 0
    property double peak: 0          // only drawn when peakVisible
    property bool peakVisible: false
    property double mark: 0          // threshold / ceiling position, 0 hides it
    property bool markVisible: false
    property string unit: "dB"
    property bool reduction: false   // value is <= 0 dB of gain being removed
    property color tint: theme.accent
    property bool enabledValue: true // false: draw the chrome, ignore the value

    implicitHeight: 20

    Text {
        id: caption
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        width: 58
        text: bar.label
        font.family: theme.fontFamily
        font.pixelSize: 10
        color: bar.enabledValue ? theme.foreground : theme.muted
    }

    Item {
        id: track

        anchors.left: caption.right
        anchors.right: readout.left
        anchors.rightMargin: 6
        anchors.verticalCenter: parent.verticalCenter
        height: 8

        function position(db) {
            // Both scales put "more" to the right: levels -60..0, reductions 0..-24.
            const span = bar.reduction ? 24.0 : 60.0
            const frac = bar.reduction ? (-db / span) : ((db + span) / span)
            return Math.max(0, Math.min(1, frac))
        }

        Rectangle {
            anchors.fill: parent
            radius: 2
            color: theme.darkerBackground
            border.width: 1
            border.color: theme.lighterBackground
        }

        Rectangle {
            x: 1
            anchors.verticalCenter: parent.verticalCenter
            height: parent.height - 2
            width: Math.max(0, track.position(bar.value) * (track.width - 2))
            radius: 1
            color: bar.enabledValue ? bar.tint : "transparent"
            opacity: 0.9
        }

        // The threshold (or ceiling) this stage works against.
        Rectangle {
            visible: bar.markVisible
            x: Math.max(0, Math.min(track.width - 2, track.position(bar.mark) * (track.width - 2)))
            anchors.verticalCenter: parent.verticalCenter
            width: 1
            height: parent.height + 6
            color: theme.foreground
            opacity: 0.5
        }

        // Peak hold: a thin tick, so a limiter catching one transient is visible
        // even though the bar shows the average.
        Rectangle {
            visible: bar.peakVisible && bar.enabledValue
            x: Math.max(0, Math.min(track.width - 2, track.position(bar.peak) * (track.width - 2)))
            anchors.verticalCenter: parent.verticalCenter
            width: 2
            height: parent.height + 4
            color: bar.tint
            opacity: 0.55
        }
    }

    Text {
        id: readout

        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 58
        horizontalAlignment: Text.AlignRight
        text: bar.enabledValue
              ? (bar.value > -0.05 ? "0.0" : bar.value.toFixed(1)) + " " + bar.unit
              : "—"
        font.family: "monospace"
        font.pixelSize: 10
        color: bar.enabledValue ? theme.brightForeground : theme.muted
    }
}
