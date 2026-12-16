import QtQuick

// A horizontal parameter slider with the label above and the value on the right.
Item {
    id: slider

    property real value: 0
    property real from: 0
    property real to: 1
    property int decimals: 1
    property string label: ""
    property string unit: ""
    property bool enabledFlag: true
    property bool editable: true

    signal edited(real value)

    implicitWidth: 260
    implicitHeight: 44
    opacity: enabledFlag ? 1 : 0.35

    readonly property real fraction: Math.max(0, Math.min(1, (value - from) / (to - from)))

    function snap(v) {
        const step = Math.pow(10, -decimals)
        v = Math.round(v / step) * step
        if (v < from) v = from
        if (v > to) v = to
        return Number(v.toFixed(decimals))
    }

    Text {
        id: caption
        anchors.left: parent.left
        anchors.right: valueText.left
        anchors.rightMargin: 6
        elide: Text.ElideRight
        text: slider.label
        font.family: theme.fontFamily
        font.pixelSize: 13
        color: theme.foreground
    }

    Text {
        id: valueText
        anchors.right: parent.right
        anchors.top: parent.top
        text: slider.value.toFixed(slider.decimals)
              + (slider.unit !== "" ? " " + slider.unit : "")
        font.family: "monospace"
        font.pixelSize: 13
        color: theme.brightForeground
    }

    Rectangle {
        id: track
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 6
        height: 5
        radius: 2
        color: theme.lighterBackground

        Rectangle {
            radius: 2
            height: parent.height
            width: slider.fraction * parent.width
            color: slider.enabledFlag ? theme.accent : theme.muted
        }

        Rectangle {
            id: handle
            width: 16
            height: 16
            radius: 8
            anchors.verticalCenter: parent.verticalCenter
            x: slider.fraction * (track.width - width)
            color: slider.enabledFlag ? theme.brightForeground : theme.muted
            border.width: 1
            border.color: track.color
        }
    }

    MouseArea {
        anchors.left: track.left
        anchors.right: track.right
        anchors.top: track.top
        anchors.bottom: track.bottom
        anchors.topMargin: -10
        anchors.bottomMargin: -6
        enabled: slider.enabledFlag && slider.editable
        cursorShape: (slider.enabledFlag && slider.editable) ? Qt.PointingHandCursor : Qt.ArrowCursor

        function valueAt(x) {
            const f = Math.max(0, Math.min(1, x / track.width))
            return slider.snap(slider.from + f * (slider.to - slider.from))
        }
        onPressed: function(mouse) {
            const v = valueAt(mouse.x)
            if (v !== slider.value)
                slider.edited(v)
        }
        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            const v = valueAt(mouse.x)
            if (v !== slider.value)
                slider.edited(v)
        }
        onWheel: function(wheel) {
            const step = wheel.angleDelta.y > 0 ? 1 : -1
            const v = slider.snap(slider.value + step * (slider.to - slider.from) / 200)
            if (v !== slider.value)
                slider.edited(v)
        }
    }
}
