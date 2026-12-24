import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The app's single window, in the same visual language as the hurusat, flexeq
// and huruverb windows: dark header bar with pixel wordmark, compact flat
// panels, a footer bar carrying chain state + status, and the log as a drawer.
// Everything it shows comes from `speechfit-ctl status` and everything it does
// is one call to that script (src/gui/ctl.cpp).
Window {
    id: window

    width: 1120
    height: 800
    minimumWidth: 1040
    minimumHeight: 720
    visible: true
    // The title carries the state so `hyprctl clients -j` reads like a status
    // line -- the cheapest way to check the window really updated.
    title: "SpeechFit · " + (ctl.sinkInstalled ? "output on" : "output off")
           + (ctl.micInstalled ? " · mic on" : "") + " · " + ctl.preset
    color: theme.background

    property bool showLog: initialShowLog

    Component.onCompleted: {
        ctl.refresh()
        window.followChain()
    }

    // The chain can be changed from a terminal while this window sits open, so
    // coming back to the window re-reads the state instead of showing a stale one.
    onActiveChanged: if (window.active && !ctl.busy) ctl.refresh()

    // The meters follow whichever chain is installed. The plugin writes one file
    // per chain class, so this is a switch between two meters, not a merge of
    // them: the output chain and the mic chain are separate processors.
    function followChain() {
        if (ctl.sinkInstalled)
            meter.media = "sink"
        else if (ctl.micInstalled)
            meter.media = "mic"
        else
            meter.media = "sink"
    }

    Connections {
        target: ctl
        function onChanged() { window.followChain() }
    }

    // One action at a time: every command restarts PipeWire, and two overlapping
    // restarts leave the graph half-built.
    function toggleOutput() {
        if (ctl.busy)
            return
        if (ctl.sinkInstalled)
            ctl.disableAll()
        else
            ctl.enableOutput()
    }

    function toggleMic() {
        if (ctl.busy)
            return
        if (ctl.micInstalled)
            ctl.disableAll()
        else
            ctl.enableMicrophone()
    }

    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; onActivated: window.toggleOutput() }
    Shortcut { sequence: "M"; context: Qt.ApplicationShortcut; onActivated: window.toggleMic() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; onActivated: if (!ctl.busy) ctl.refresh() }
    Shortcut { sequence: "L"; context: Qt.ApplicationShortcut; onActivated: window.showLog = !window.showLog }
    Shortcut { sequence: "1"; context: Qt.ApplicationShortcut; onActivated: window.pick(0) }
    Shortcut { sequence: "2"; context: Qt.ApplicationShortcut; onActivated: window.pick(1) }
    Shortcut { sequence: "3"; context: Qt.ApplicationShortcut; onActivated: window.pick(2) }
    Shortcut { sequence: "4"; context: Qt.ApplicationShortcut; onActivated: window.pick(3) }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Ctrl+Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }

    function pick(index) {
        const rows = ctl.presets
        if (index < 0 || index >= rows.length || ctl.busy)
            return
        const name = rows[index].name
        if (name !== ctl.preset)
            ctl.selectPreset(name)
    }

    Rectangle {
        anchors.fill: parent
        color: theme.background
        radius: theme.radius

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 6

            // ------------------------------------------------------------------ header
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                color: theme.darkBackground
                radius: 4

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10

                    Text {
                        text: qsTr("SPEECHFIT")
                        font.family: theme.pixelFontFamily
                        font.pixelSize: 22
                        font.bold: true
                        color: theme.brightForeground
                    }

                    Text {
                        text: qsTr("speech compressor + limiter")
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.muted
                    }

                    Item { Layout.fillWidth: true }

                    Text {
                        text: qsTr("O output · M mic · 1–4 preset · L log")
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: theme.muted
                        opacity: 0.8
                    }

                    Rectangle {
                        radius: 3
                        color: theme.darkBackground
                        border.width: 1
                        border.color: (ctl.sinkInstalled || ctl.micInstalled) ? theme.accent
                                                                             : theme.lighterBackground
                        implicitWidth: stateLabel.implicitWidth + 16
                        implicitHeight: 24

                        Text {
                            id: stateLabel
                            anchors.centerIn: parent
                            text: ctl.busy ? qsTr("working")
                                           : (ctl.sinkInstalled || ctl.micInstalled) ? qsTr("chain live")
                                                                                    : qsTr("bypassed")
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            font.bold: ctl.sinkInstalled || ctl.micInstalled
                            color: (ctl.sinkInstalled || ctl.micInstalled) ? theme.accent : theme.muted
                        }
                    }
                }
            }

            // ------------------------------------------------------------------ presets
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 26
                spacing: 8

                Text {
                    text: qsTr("preset")
                    font.family: theme.fontFamily
                    font.pixelSize: 11
                    font.bold: true
                    color: theme.brightForeground
                }

                PresetSelector {
                    objectName: "preset-selector"
                    Layout.preferredWidth: 460
                    Layout.minimumWidth: 320
                    Layout.fillHeight: true
                    presets: ctl.presets
                    current: ctl.preset
                    onPicked: function(name) {
                        if (!ctl.busy && name !== ctl.preset)
                            ctl.selectPreset(name)
                    }
                }

                Text {
                    text: ctl.sinkInstalled || ctl.micInstalled
                          ? qsTr("click to switch the live chain · PipeWire restarts, ~2 s of silence")
                          : qsTr("stored for the next enable")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.muted
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }

                Text {
                    visible: ctl.busy
                    text: qsTr("waiting for the running command")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.yellow
                }

                Text {
                    text: ctl.busy ? qsTr("wait") : qsTr("1–4")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.lighterBackground
                }
            }

            // ------------------------------------------------------- user preset controls
            UserPresetEditor {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 540
                Layout.minimumHeight: 300
            }

            // ------------------------------------------------------------- meters (bottom)
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 144
                Layout.minimumHeight: 132
                radius: 4
                color: theme.darkBackground

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 2

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: qsTr("METERS")
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            font.bold: true
                            color: theme.accent
                        }

                        Text {
                            text: meter.media === "mic" ? qsTr("microphone") : qsTr("output")
                            font.family: theme.fontFamily
                            font.pixelSize: 10
                            color: theme.muted
                        }

                        Item { Layout.fillWidth: true }

                        Rectangle {
                            radius: 2
                            color: "transparent"
                            border.width: 1
                            border.color: meter.live ? theme.green : theme.lighterBackground
                            implicitWidth: meterState.implicitWidth + 12
                            implicitHeight: 16

                            Text {
                                id: meterState
                                anchors.centerIn: parent
                                text: meter.state === "live" ? qsTr("live")
                                    : meter.state === "silent" ? qsTr("silent")
                                    : meter.state === "stalled" ? qsTr("stalled")
                                    : meter.state === "stopped" ? qsTr("chain stopped")
                                    : meter.state === "unknown" ? qsTr("unreadable")
                                    : qsTr("no meters")
                                font.family: theme.fontFamily
                                font.pixelSize: 9
                                color: meter.live ? theme.green : theme.muted
                            }
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: 20
                        rowSpacing: 0

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("in")
                            value: meter.inRmsDb
                            peak: meter.heldInPeakDb
                            peakVisible: true
                            mark: meter.compThresholdDb
                            markVisible: true
                            tint: meter.inPeakDb >= meter.ceilingDb ? theme.red : theme.muted
                            enabledValue: meter.live
                        }

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("out")
                            value: meter.outRmsDb
                            peak: meter.heldOutPeakDb
                            peakVisible: true
                            mark: meter.ceilingDb
                            markVisible: true
                            tint: meter.outPeakDb >= meter.ceilingDb - 0.05 ? theme.yellow : theme.green
                            enabledValue: meter.live
                        }

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("gate")
                            value: meter.gateAvgDb
                            peak: meter.gatePeakDb
                            peakVisible: true
                            reduction: true
                            tint: theme.muted
                            enabledValue: meter.live
                        }

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("comp")
                            value: meter.compAvgDb
                            peak: meter.compPeakDb
                            peakVisible: true
                            reduction: true
                            tint: theme.accent
                            enabledValue: meter.live
                        }

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("de-ess")
                            value: -meter.deessAvgDb
                            peak: -meter.deessPeakDb
                            peakVisible: true
                            reduction: true
                            tint: theme.yellow
                            enabledValue: meter.live
                        }

                        MeterBar {
                            Layout.fillWidth: true
                            label: qsTr("limiter")
                            value: meter.limiterAvgDb
                            peak: meter.limiterPeakDb
                            peakVisible: true
                            reduction: true
                            tint: theme.red
                            enabledValue: meter.live
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16

                        Text {
                            Layout.fillWidth: true
                            visible: meter.configPresent
                            text: !meter.configCompared
                                  ? qsTr("config written — waiting for the chain to publish what it got")
                                  : meter.configMatches
                                    ? qsTr("config and the running chain agree")
                                    : qsTr("config mismatch — ") + meter.configDetail
                            font.family: theme.fontFamily
                            font.pixelSize: 9
                            color: !meter.configCompared ? theme.muted
                                 : meter.configMatches ? theme.green : theme.red
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            text: meter.state === "off"
                                  ? qsTr("no meter file — the plugin publishes one when it is loaded")
                                  : meter.state === "stopped"
                                    ? qsTr("the chain stopped; values are the last it published")
                                    : meter.state === "stalled"
                                      ? qsTr("no updates for 0.6 s — nothing is playing through it, or the chain is wedged")
                                      : qsTr("markers: compressor threshold on in, ceiling on out")
                            font.family: theme.fontFamily
                            font.pixelSize: 9
                            color: theme.muted
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            // ------------------------------------------------------------------- footer
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: theme.darkerBackground

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 32
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        spacing: 8
                        Text { text: qsTr("in"); font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted }
                        ComboBox {
                            id: inputPicker
                            objectName: "inputPicker"
                            enabled: !ctl.racked
                            opacity: ctl.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 230
                            model: ctl.inputLabels
                            // The widget writes currentIndex itself on
                            // activation, which kills a plain `currentIndex:`
                            // binding for good — then a failed switch (or a
                            // change made from the terminal) could never be
                            // reflected back. A Binding object survives that
                            // write, so the picker keeps tracking the model.
                            Binding {
                                target: inputPicker
                                property: "currentIndex"
                                value: ctl.inputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: ctl.setInputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 11
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: inputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: inputPicker.height; width: inputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: inputPicker.delegateModel; currentIndex: inputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Text { text: qsTr("out"); font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted }
                        ComboBox {
                            id: outputPicker
                            objectName: "outputPicker"
                            enabled: !ctl.racked
                            opacity: ctl.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 220
                            model: ctl.outputLabels
                            Binding {
                                target: outputPicker
                                property: "currentIndex"
                                value: ctl.outputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: ctl.setOutputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 11
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: outputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: outputPicker.height; width: outputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: outputPicker.delegateModel; currentIndex: outputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Text { text: qsTr("mic"); font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted }
                        ComboBox {
                            id: micPicker
                            objectName: "micPicker"
                            Layout.preferredWidth: 200
                            model: ctl.micLabels
                            Binding {
                                target: micPicker
                                property: "currentIndex"
                                value: ctl.micIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: ctl.setMicInputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 11
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: micPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: micPicker.height; width: micPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: micPicker.delegateModel; currentIndex: micPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Text {
                            visible: ctl.racked
                            objectName: "rackHint"
                            text: qsTr("slot %1 — in/out follow the chain (routing is set in hururack)").arg(ctl.rackSlot + 1)
                            font.family: theme.fontFamily; font.pixelSize: 10
                            color: theme.yellow
                        }
                        Rectangle {
                            objectName: "devicesRefresh"
                            enabled: !ctl.racked
                            width: 74; height: 22; radius: 3
                            color: theme.lighterBackground
                            opacity: ctl.racked ? 0.45 : (ctl.busy ? 0.6 : 1)
                            Text { anchors.centerIn: parent; text: qsTr("refresh"); font.family: theme.fontFamily; font.pixelSize: 10; color: theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: ctl.refreshDevices() }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 28
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        spacing: 14

                    ActionButton {
                        objectName: "outputButton"
                        label: qsTr("output: ") + (ctl.sinkInstalled ? qsTr("on") : qsTr("off"))
                        primary: ctl.sinkInstalled
                        enabledFlag: !ctl.busy
                        onClicked: window.toggleOutput()
                    }

                    ActionButton {
                        objectName: "micButton"
                        label: qsTr("mic: ") + (ctl.micInstalled ? qsTr("on") : qsTr("off"))
                        primary: ctl.micInstalled
                        enabledFlag: !ctl.busy
                        onClicked: window.toggleMic()
                    }

                    ActionButton {
                        objectName: "routeButton"
                        visible: ctl.sinkInstalled
                        label: ctl.routed ? qsTr("route: chain") : qsTr("route: hardware")
                        primary: ctl.routed
                        enabledFlag: !ctl.busy
                        onClicked: ctl.routed ? ctl.routeToHardware() : ctl.routeToChain()
                    }

                    Text {
                        text: (ctl.sinkInstalled || ctl.micInstalled) ? "● chain live"
                              : (ctl.busy ? "◌ working" : "○ chain idle")
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: ctl.busy ? theme.yellow
                             : (ctl.sinkInstalled || ctl.micInstalled) ? theme.green : theme.muted
                    }

                    Text {
                        text: ctl.busy
                              ? qsTr("running: a chain restart drops audio for about 2 s")
                              : ctl.scanning
                                ? qsTr("reading the state…")
                                : (ctl.lastResult !== "" ? ctl.lastResult
                                                         : (ctl.racked ? qsTr("rack slot %1 · output chain").arg(ctl.rackSlot + 1)
                                                                       : qsTr("idle")))
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: ctl.busy ? theme.yellow : theme.muted
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    Text {
                        text: qsTr("plugin ") + (ctl.pluginPresent ? qsTr("ok") : qsTr("missing"))
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: ctl.pluginPresent ? theme.green : theme.red
                    }

                    Text {
                        text: qsTr("L log %1").arg(window.showLog ? "on" : "off")
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: theme.muted
                    }
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------------ log
    // A drawer over the bottom, not another row in the layout.
    Rectangle {
        id: logDrawer

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 170
        visible: window.showLog
        z: 10

        color: theme.darkerBackground
        border.width: 1
        border.color: theme.lighterBackground

        Column {
            anchors.fill: parent
            anchors.margins: 10
            spacing: 6

            Row {
                spacing: 8

                Text {
                    text: qsTr("command log")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    font.bold: true
                    color: theme.brightForeground
                }

                Text {
                    text: qsTr("L to hide")
                    font.family: theme.fontFamily
                    font.pixelSize: 10
                    color: theme.lighterBackground
                }
            }

            Flickable {
                id: logView
                width: parent.width
                height: parent.height - 22
                clip: true
                contentHeight: logArea.implicitHeight
                flickableDirection: Flickable.VerticalFlick
                boundsBehavior: Flickable.StopAtBounds

                function atEnd() {
                    return contentY + height >= contentHeight - 8
                }

                Connections {
                    target: ctl
                    function onLogChanged() {
                        if (logView.atEnd())
                            Qt.callLater(function() {
                                logView.contentY = Math.max(0, logView.contentHeight - logView.height)
                            })
                    }
                }

                TextArea {
                    id: logArea
                    width: logView.width
                    text: ctl.logText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextArea.WrapAnywhere
                    color: theme.muted
                    font.family: "monospace"
                    font.pixelSize: 10
                    background: null
                }
            }
        }
    }
}
