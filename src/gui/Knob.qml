import QtQuick

// One rotary control: drag up/down to turn, wheel for small steps. The value
// readout is part of the control, so a knob is never a mystery position.
Item {
    id: knob

    property real value: 0
    property real from: 0
    property real to: 1
    property int decimals: 1
    property string label: ""
    property string unit: ""
    property bool enabledFlag: true
    property bool editable: true

    signal edited(real value)

    implicitWidth: 132
    implicitHeight: 112
    opacity: enabledFlag ? 1 : 0.35

    // -135 deg (fully left) to +135 deg (fully right), measured from the top.
    readonly property real sweep: 270
    readonly property real fraction: Math.max(0, Math.min(1, (value - from) / (to - from)))
    readonly property real angle: -135 + fraction * sweep

    function snap(v) {
        const step = Math.pow(10, -decimals)
        v = Math.round(v / step) * step
        if (v < from) v = from
        if (v > to) v = to
        return Number(v.toFixed(decimals))
    }

    Text {
        id: caption
        anchors.horizontalCenter: parent.horizontalCenter
        y: 0
        width: parent.width
        text: knob.label
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        font.family: theme.fontFamily
        font.pixelSize: 12
        color: theme.foreground
    }

    Canvas {
        id: dial
        anchors.horizontalCenter: parent.horizontalCenter
        y: 16
        width: 68
        height: 68

        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const cx = width / 2
            const cy = height / 2
            const r = width / 2 - 6
            const start = (-135 - 90) * Math.PI / 180
            const end = (135 - 90) * Math.PI / 180
            const cur = (knob.angle - 90) * Math.PI / 180

            ctx.lineWidth = 4
            ctx.lineCap = "round"
            ctx.strokeStyle = theme.lighterBackground
            ctx.beginPath()
            ctx.arc(cx, cy, r, start, end)
            ctx.stroke()

            ctx.strokeStyle = knob.enabledFlag ? theme.accent : theme.muted
            ctx.beginPath()
            ctx.arc(cx, cy, r, start, cur)
            ctx.stroke()

            // The pointer: a short line from near the centre to the rim.
            const px = cx + Math.cos(cur) * (r - 4)
            const py = cy + Math.sin(cur) * (r - 4)
            ctx.strokeStyle = theme.brightForeground
            ctx.lineWidth = 2
            ctx.beginPath()
            ctx.moveTo(cx + Math.cos(cur) * 7, cy + Math.sin(cur) * 7)
            ctx.lineTo(px, py)
            ctx.stroke()

            ctx.fillStyle = theme.darkBackground
            ctx.beginPath()
            ctx.arc(cx, cy, 6, 0, Math.PI * 2)
            ctx.fill()
            ctx.strokeStyle = theme.lighterBackground
            ctx.lineWidth = 1
            ctx.stroke()
        }

        Connections {
            target: knob
            function onFractionChanged() { dial.requestPaint() }
            function onEnabledFlagChanged() { dial.requestPaint() }
        }
    }

    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 88
        width: parent.width
        text: knob.value.toFixed(knob.decimals) + (knob.unit !== "" ? " " + knob.unit : "")
        horizontalAlignment: Text.AlignHCenter
        font.family: "monospace"
        font.pixelSize: 12
        color: theme.brightForeground
    }

    MouseArea {
        id: area
        anchors.top: parent.top
        anchors.topMargin: 16
        anchors.horizontalCenter: parent.horizontalCenter
        width: 68
        height: 68
        hoverEnabled: true
        enabled: knob.enabledFlag && knob.editable
        cursorShape: (knob.enabledFlag && knob.editable) ? Qt.PointingHandCursor : Qt.ArrowCursor

        property real pressY: 0
        property real pressValue: 0

        onPressed: function(mouse) {
            pressY = mouse.y
            pressValue = knob.value
        }
        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            // 140 px of travel covers the whole range; the pointer follows the
            // value, so the drag and the dial cannot drift apart.
            const span = knob.to - knob.from
            const v = knob.snap(pressValue + (pressY - mouse.y) / 140 * span)
            if (v !== knob.value)
                knob.edited(v)
        }
        onWheel: function(wheel) {
            const step = wheel.angleDelta.y > 0 ? 1 : -1
            const v = knob.snap(knob.value + step * (knob.to - knob.from) / 200)
            if (v !== knob.value)
                knob.edited(v)
        }
    }
}
