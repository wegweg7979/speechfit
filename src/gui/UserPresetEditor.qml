import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The user preset editor: the one preset whose numbers belong to the user.
// Values are loaded from `speechfit --get-user` and saved by handing the whole
// set back to `speechfit --preset user … --save-user`, so the CLI stays the only
// thing that decides what a valid user preset is.
Rectangle {
    id: editor

    anchors.fill: parent
    z: 30
    visible: window.showUserEditor
    color: theme.darkerBackground

    property var values: ({})
    property string errorText: ""
    // The keys and bounds mirror src/speechfit_user.c; the CLI checks them
    // again when saving, this copy is only what the fields show.
    property var fieldModel: [
        { key: "hpf",          label: "high-pass",       unit: "Hz",   min: 20,   max: 500,   fallback: "85" },
        { key: "mud",          label: "mid cut",         unit: "dB",   min: -12,  max: 0,     fallback: "-2.0" },
        { key: "pres_hz",      label: "presence freq",   unit: "Hz",   min: 1000, max: 8000,  fallback: "2800" },
        { key: "presence",     label: "presence",        unit: "dB",   min: -6,   max: 12,    fallback: "3.5" },
        { key: "clarity",      label: "clarity",         unit: "dB",   min: -6,   max: 12,    fallback: "2.0" },
        { key: "deess",        label: "de-ess amount",   unit: "dB",   min: 0,    max: 12,    fallback: "5.0" },
        { key: "deess_thr",    label: "de-ess threshold", unit: "dB",  min: -45,  max: -10,   fallback: "-30.0" },
        { key: "threshold",    label: "comp threshold",  unit: "dBFS", min: -48,  max: 0,     fallback: "-22.0" },
        { key: "ratio",        label: "comp ratio",      unit: ":1",   min: 1,    max: 20,    fallback: "3.00" },
        { key: "attack",       label: "comp attack",     unit: "ms",   min: 0.1,  max: 100,   fallback: "8.0" },
        { key: "release",      label: "comp release",    unit: "ms",   min: 10,   max: 2000,  fallback: "120" },
        { key: "release_tail", label: "release tail",    unit: "ms",   min: 0,    max: 5000,  fallback: "0" },
        { key: "makeup",       label: "makeup gain",     unit: "dB",   min: -12,  max: 30,    fallback: "6.0" },
        { key: "knee",         label: "comp knee",       unit: "dB",   min: 0,    max: 24,    fallback: "6.0" },
        { key: "gate",         label: "gate threshold",  unit: "dBFS", min: -90,  max: -20,   fallback: "-55" },
        { key: "gate_ratio",   label: "gate ratio",      unit: ":1",   min: 0.5,  max: 10,    fallback: "1.50" },
        { key: "gate_range",   label: "gate range",      unit: "dB",   min: 0,    max: 60,    fallback: "18" },
        { key: "ceiling",      label: "limiter ceiling", unit: "dBFS", min: -12,  max: 0,     fallback: "-1.5" }
    ]

    function load() {
        var base = {}
        for (var i = 0; i < fieldModel.length; i++)
            base[fieldModel[i].key] = fieldModel[i].fallback
        var fromCli = ctl.userValues()
        for (var k in fromCli)
            if (base[k] !== undefined)
                base[k] = fromCli[k]
        values = base
        errorText = ""
    }

    function collect() {
        var out = {}
        for (var i = 0; i < fieldModel.length; i++) {
            var field = fieldModel[i]
            var cell = fieldRepeater.itemAt(i)
            var text = cell ? cell.value.trim() : ""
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
        errorText = ""
        return out
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 80, 700)
        height: parent.height - 70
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
                    text: qsTr("your own settings · defaults are the speech preset")
                    font.family: theme.fontFamily
                    font.pixelSize: 11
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
                contentHeight: fieldGrid.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                GridLayout {
                    id: fieldGrid
                    width: parent.width
                    columns: 2
                    columnSpacing: 22
                    rowSpacing: 6

                    Repeater {
                        id: fieldRepeater
                        model: editor.fieldModel

                        RowLayout {
                            id: cell
                            Layout.fillWidth: true
                            spacing: 8

                            property alias value: fieldInput.text

                            Text {
                                text: modelData.label
                                font.family: theme.fontFamily
                                font.pixelSize: 11
                                color: theme.foreground
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                Layout.minimumWidth: 90
                            }

                            TextField {
                                id: fieldInput
                                Layout.preferredWidth: 78
                                Layout.minimumWidth: 78
                                text: editor.values[modelData.key] !== undefined
                                      ? String(editor.values[modelData.key]) : ""
                                color: theme.brightForeground
                                font.family: "monospace"
                                font.pixelSize: 11
                                selectionColor: theme.accent
                                selectedTextColor: theme.darkerBackground
                                selectByMouse: true
                                background: Rectangle {
                                    radius: Math.min(3, theme.radius)
                                    color: theme.darkBackground
                                    border.width: 1
                                    border.color: fieldInput.activeFocus ? theme.accent
                                                                         : theme.lighterBackground
                                }
                            }

                            Text {
                                text: modelData.unit
                                font.family: theme.fontFamily
                                font.pixelSize: 10
                                color: theme.muted
                                Layout.preferredWidth: 36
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
