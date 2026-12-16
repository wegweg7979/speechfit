import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The user preset editor: the one preset whose numbers belong to the user.
// Every parameter is a control -- knobs for the tone stage, sliders for the
// compressor and gate, and a switch for each stage that can be turned off -- and
// the value readout sits beside it. Values load from `speechfit --get-user` and
// save by handing the whole set back to `speechfit --preset user … --save-user`,
// so the CLI stays the only thing that decides what a valid user preset is.
Rectangle {
    id: editor

    anchors.fill: parent
    z: 30
    visible: window.showUserEditor
    color: theme.darkerBackground

    property var values: ({})
    property string errorText: ""

    // Stage switches. Disabled stages are stored as the values the DSP already
    // understands as "off" (gate threshold <= -89, de-ess amount 0, release tail
    // 0), and each remembers the last usable setting for when it is turned back on.
    property bool deessOn: true
    property bool gateOn: false
    property bool tailOn: false
    property real deessMemo: 5
    property real gateMemo: -55
    property real tailMemo: 400

    // The keys, bounds and display precision mirror src/speechfit_user.c; the
    // CLI checks them again when saving. `section` picks which control draws the
    // field: knobs for the tone row, sliders for compressor/gate/limiter.
    property var fieldModel: [
        { key: "hpf",          label: "high-pass",       unit: "Hz",   min: 20,   max: 500,   decimals: 0, fallback: "85",    section: "tone" },
        { key: "mud",          label: "mid cut",         unit: "dB",   min: -12,  max: 0,     decimals: 1, fallback: "-2.0",  section: "tone" },
        { key: "pres_hz",      label: "presence freq",   unit: "Hz",   min: 1000, max: 8000,  decimals: 0, fallback: "2800",  section: "tone" },
        { key: "presence",     label: "presence",        unit: "dB",   min: -6,   max: 12,    decimals: 1, fallback: "3.5",   section: "tone" },
        { key: "clarity",      label: "clarity",         unit: "dB",   min: -6,   max: 12,    decimals: 1, fallback: "2.0",   section: "tone" },
        { key: "deess",        label: "de-ess amount",   unit: "dB",   min: 0,    max: 12,    decimals: 1, fallback: "5.0",   section: "tone" },
        { key: "deess_thr",    label: "de-ess threshold", unit: "dB",  min: -45,  max: -10,   decimals: 1, fallback: "-30.0", section: "tone" },
        { key: "threshold",    label: "comp threshold",  unit: "dBFS", min: -48,  max: 0,     decimals: 1, fallback: "-22.0", section: "comp" },
        { key: "ratio",        label: "comp ratio",      unit: ":1",   min: 1,    max: 20,    decimals: 2, fallback: "3.00",  section: "comp" },
        { key: "attack",       label: "comp attack",     unit: "ms",   min: 0.1,  max: 100,   decimals: 1, fallback: "8.0",   section: "comp" },
        { key: "release",      label: "comp release",    unit: "ms",   min: 10,   max: 2000,  decimals: 0, fallback: "120",   section: "comp" },
        { key: "release_tail", label: "release tail",    unit: "ms",   min: 0,    max: 5000,  decimals: 0, fallback: "0",     section: "comp" },
        { key: "makeup",       label: "makeup gain",     unit: "dB",   min: -12,  max: 30,    decimals: 1, fallback: "6.0",   section: "comp" },
        { key: "knee",         label: "comp knee",       unit: "dB",   min: 0,    max: 24,    decimals: 1, fallback: "6.0",   section: "comp" },
        { key: "gate",         label: "gate threshold",  unit: "dBFS", min: -90,  max: -20,   decimals: 0, fallback: "-55",   section: "gate" },
        { key: "gate_ratio",   label: "gate ratio",      unit: ":1",   min: 0.5,  max: 10,    decimals: 2, fallback: "1.50",  section: "gate" },
        { key: "gate_range",   label: "gate range",      unit: "dB",   min: 0,    max: 60,    decimals: 0, fallback: "18",    section: "gate" },
        { key: "ceiling",      label: "limiter ceiling", unit: "dBFS", min: -12,  max: 0,     decimals: 1, fallback: "-1.5",  section: "gate" }
    ]

    property var toneFields: fieldModel.filter(function(f) { return f.section === "tone" })
    property var compFields: fieldModel.filter(function(f) { return f.section === "comp" })
    property var gateFields: fieldModel.filter(function(f) { return f.section === "gate" })

    function fmt(v, decimals) {
        return Number(v).toFixed(decimals)
    }

    function fieldFor(key) {
        for (var i = 0; i < fieldModel.length; i++)
            if (fieldModel[i].key === key)
                return fieldModel[i]
        return null
    }

    function setValue(key, text) {
        var copy = {}
        for (var k in values)
            copy[k] = values[k]
        copy[key] = text
        values = copy
    }

    function load() {
        var raw = {}
        for (var i = 0; i < fieldModel.length; i++)
            raw[fieldModel[i].key] = fieldModel[i].fallback
        var fromCli = ctl.userValues()
        for (var k in fromCli)
            if (raw[k] !== undefined)
                raw[k] = fromCli[k]

        // Normalise every field to its display precision so the controls and the
        // saved file always agree on how many decimals a key carries.
        var norm = {}
        for (var j = 0; j < fieldModel.length; j++) {
            var f = fieldModel[j]
            var n = Number(raw[f.key])
            if (isNaN(n))
                n = Number(f.fallback)
            norm[f.key] = fmt(n, f.decimals)
        }
        values = norm

        deessOn = Number(norm.deess) > 0
        deessMemo = deessOn ? Number(norm.deess) : 5
        gateOn = Number(norm.gate) > -89
        gateMemo = gateOn ? Number(norm.gate) : -55
        tailOn = Number(norm.release_tail) > 1
        tailMemo = tailOn ? Number(norm.release_tail) : 400
        errorText = ""
    }

    function onSwitch(which, on) {
        if (which === "deess") {
            deessOn = on
            if (on) {
                setValue("deess", fmt(deessMemo, 1))
            } else {
                var d = Number(values.deess)
                if (d > 0)
                    deessMemo = d
                setValue("deess", "0.0")
            }
        } else if (which === "gate") {
            gateOn = on
            if (on) {
                setValue("gate", fmt(gateMemo, 0))
            } else {
                var g = Number(values.gate)
                if (g > -89)
                    gateMemo = g
                setValue("gate", "-90")
            }
        } else if (which === "tail") {
            tailOn = on
            if (on) {
                setValue("release_tail", fmt(tailMemo, 0))
            } else {
                var t = Number(values.release_tail)
                if (t > 1)
                    tailMemo = t
                setValue("release_tail", "0")
            }
        }
    }

    function collect() {
        var out = {}
        for (var i = 0; i < fieldModel.length; i++) {
            var field = fieldModel[i]
            var text = ("" + (values[field.key] !== undefined ? values[field.key] : "")).trim()
            var number = Number(text)
            if (text === "" || isNaN(number)) {
                errorText = field.label + " needs a number"
                return null
            }
            if (number < field.min || number > field.max) {
                errorText = field.label + " must be between " + field.min + " and " + field.max
                            + " " + field.unit
                return null
            }
            out[field.key] = text
        }
        // Switch states win over whatever the disabled controls still show.
        if (!gateOn)
            out.gate = "-90"
        if (!deessOn)
            out.deess = "0.0"
        if (!tailOn)
            out.release_tail = "0"
        errorText = ""
        return out
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 60, 760)
        height: parent.height - 40
        radius: Math.min(6, theme.radius)
        color: theme.background
        border.width: 1
        border.color: theme.lighterBackground

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Text {
                    text: qsTr("user preset")
                    font.family: theme.fontFamily
                    font.pixelSize: 14
                    font.bold: true
                    color: theme.brightForeground
                }

                Text {
                    text: qsTr("your own settings · defaults are the speech preset · drag a knob or slider, or use the wheel")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.muted
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }

            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: controls.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: controls
                    width: parent.width
                    spacing: 12

                    // ------------------------------------------------- tone (knobs)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: qsTr("tone")
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.brightForeground
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 1
                            color: theme.lighterBackground
                        }

                        ToggleSwitch {
                            objectName: "switch-deess"
                            label: qsTr("de-ess")
                            checked: editor.deessOn
                            onToggled: function(on) { editor.onSwitch("deess", on) }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 4
                        columnSpacing: 6
                        rowSpacing: 8

                        Repeater {
                            model: editor.toneFields

                            Knob {
                                objectName: "knob-" + modelData.key
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: 150
                                label: modelData.label
                                unit: modelData.unit
                                from: modelData.min
                                to: modelData.max
                                decimals: modelData.decimals
                                enabledFlag: (modelData.key === "deess" || modelData.key === "deess_thr")
                                             ? editor.deessOn : true
                                value: Number(editor.values[modelData.key] !== undefined
                                              ? editor.values[modelData.key] : modelData.fallback)
                                onEdited: function(v) {
                                    editor.setValue(modelData.key, editor.fmt(v, modelData.decimals))
                                }
                            }
                        }
                    }

                    // ------------------------------------------- compressor (sliders)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: qsTr("compressor")
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.brightForeground
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 1
                            color: theme.lighterBackground
                        }

                        ToggleSwitch {
                            objectName: "switch-tail"
                            label: qsTr("two-stage release")
                            checked: editor.tailOn
                            onToggled: function(on) { editor.onSwitch("tail", on) }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 24
                        rowSpacing: 6

                        Repeater {
                            model: editor.compFields

                            ParamSlider {
                                objectName: "slider-" + modelData.key
                                Layout.fillWidth: true
                                label: modelData.label
                                unit: modelData.unit
                                from: modelData.min
                                to: modelData.max
                                decimals: modelData.decimals
                                enabledFlag: modelData.key === "release_tail" ? editor.tailOn : true
                                value: Number(editor.values[modelData.key] !== undefined
                                              ? editor.values[modelData.key] : modelData.fallback)
                                onEdited: function(v) {
                                    editor.setValue(modelData.key, editor.fmt(v, modelData.decimals))
                                }
                            }
                        }
                    }

                    // ------------------------------------------- gate + limiter (sliders)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: qsTr("gate & limiter")
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.brightForeground
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            height: 1
                            color: theme.lighterBackground
                        }

                        ToggleSwitch {
                            objectName: "switch-gate"
                            label: qsTr("gate")
                            checked: editor.gateOn
                            onToggled: function(on) { editor.onSwitch("gate", on) }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 24
                        rowSpacing: 6

                        Repeater {
                            model: editor.gateFields

                            ParamSlider {
                                objectName: "slider-" + modelData.key
                                Layout.fillWidth: true
                                label: modelData.label
                                unit: modelData.unit
                                from: modelData.min
                                to: modelData.max
                                decimals: modelData.decimals
                                enabledFlag: modelData.key === "ceiling"
                                             ? true : (modelData.key === "gate" ? true : editor.gateOn)
                                value: Number(editor.values[modelData.key] !== undefined
                                              ? editor.values[modelData.key] : modelData.fallback)
                                onEdited: function(v) {
                                    editor.setValue(modelData.key, editor.fmt(v, modelData.decimals))
                                }
                            }
                        }
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                visible: editor.errorText !== ""
                text: editor.errorText
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.red
                elide: Text.ElideRight
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    text: ctl.preset === "user"
                          ? qsTr("saved values apply to the live chain at once")
                          : qsTr("pick the user preset to hear it")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.muted
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                ActionButton {
                    label: qsTr("cancel")
                    enabledFlag: !ctl.busy
                    onClicked: window.showUserEditor = false
                }

                ActionButton {
                    label: qsTr("save")
                    enabledFlag: !ctl.busy
                    onClicked: {
                        const values = editor.collect()
                        if (values === null)
                            return
                        if (ctl.saveUserPreset(values))
                            window.showUserEditor = false
                        else
                            editor.errorText = ctl.lastResult
                    }
                }

                ActionButton {
                    label: qsTr("save & use")
                    primary: true
                    enabledFlag: !ctl.busy
                    onClicked: {
                        const values = editor.collect()
                        if (values === null)
                            return
                        if (!ctl.saveUserPreset(values)) {
                            editor.errorText = ctl.lastResult
                            return
                        }
                        window.showUserEditor = false
                        if (ctl.preset !== "user")
                            ctl.selectPreset("user")
                    }
                }
            }
        }
    }
}
