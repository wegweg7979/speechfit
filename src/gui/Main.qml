import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The app's single window. Everything it shows comes from `speechfit-ctl status`
// and everything it does is one call to that script (src/gui/ctl.cpp).
ApplicationWindow {
    id: window

    width: 940
    // Six meter rows plus the parameter dump need the height: sized to the
    // content, and the panes absorb the slack.
    height: 760
    minimumWidth: 780
    minimumHeight: 700
    visible: true
    // The title carries the state so `hyprctl clients -j` reads like a status
    // line -- the cheapest way to check the window really updated.
    title: "SpeechFit · " + (ctl.sinkInstalled ? "output on" : "output off")
           + (ctl.micInstalled ? " · mic on" : "") + " · " + ctl.preset
    color: theme.background

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.primary: theme.accent
    Material.roundedScale: theme.radius > 0 ? Material.Medium : Material.NotRounded

    property bool showLog: initialShowLog
    // The user-preset editor is a drawer over the whole window (UserPresetEditor.qml).
    property bool showUserEditor: false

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
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        // Escape closes the editor first; quitting is the second press.
        onActivated: {
            if (window.showUserEditor)
                window.showUserEditor = false
            else
                Qt.quit()
        }
    }
    Shortcut {
        sequence: "E"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (!ctl.busy && !window.showUserEditor)
                window.openUserEditor()
        }
    }

    function openUserEditor() {
        userEditor.load()
        window.showUserEditor = true
    }

    function pick(index) {
        const rows = ctl.presets
        if (index < 0 || index >= rows.length || ctl.busy)
            return
        const name = rows[index].name
        if (name !== ctl.preset)
            ctl.selectPreset(name)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 12

        // ------------------------------------------------------------------ header
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Text {
                text: qsTr("SpeechFit")
                font.family: theme.pixelFontFamily
                font.pixelSize: 26
                color: theme.brightForeground
            }

            Text {
                text: qsTr("speech compressor + limiter")
                font.family: theme.fontFamily
                font.pixelSize: 12
                color: theme.muted
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: 5
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                radius: Math.min(4, theme.radius)
                color: theme.darkBackground
                border.width: 1
                border.color: (ctl.sinkInstalled || ctl.micInstalled) ? theme.accent
                                                                     : theme.lighterBackground
                implicitWidth: stateLabel.implicitWidth + 20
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

        // ------------------------------------------------------------------- chains
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            ChainTile {
                Layout.fillWidth: true
                title: qsTr("Output")
                subtitle: qsTr("Every app's audio, system-wide, through the PipeWire sink")
                installed: ctl.sinkInstalled
                routed: ctl.routed
                showRoute: true
                busy: ctl.busy
                detail: ctl.sinkInstalled
                        ? (ctl.nodes === ""
                           ? qsTr("config written, but no node in the graph — restart the chain")
                           : (ctl.routed ? qsTr("default sink → speechfit.sink")
                                         : qsTr("chain installed, audio still on hardware")))
                        : qsTr("not installed")
                onToggled: window.toggleOutput()
                onRouteToggled: ctl.routed ? ctl.routeToHardware() : ctl.routeToChain()
            }

            ChainTile {
                Layout.fillWidth: true
                title: qsTr("Microphone")
                subtitle: qsTr("An enhanced copy of your mic as a second source")
                installed: ctl.micInstalled
                routed: false
                showRoute: false
                busy: ctl.busy
                detail: ctl.micInstalled
                        ? (ctl.nodes.indexOf("speechfit.mic") >= 0
                           ? qsTr("source speechfit.mic is in the graph")
                           : qsTr("config written, but no node in the graph — restart the chain"))
                        : qsTr("not installed")
                onToggled: window.toggleMic()
            }
        }

        // ------------------------------------------------------------------ presets
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Text {
                text: qsTr("preset")
                font.family: theme.fontFamily
                font.pixelSize: 12
                font.bold: true
                color: theme.brightForeground
            }

            Text {
                text: ctl.sinkInstalled || ctl.micInstalled
                      ? qsTr("click to switch the live chain · PipeWire restarts, ~2 s of silence")
                      : qsTr("stored for the next enable")
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.muted
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                // A click that lands while a command is running does nothing, so
                // say why instead of swallowing it.
                visible: ctl.busy
                text: qsTr("waiting for the running command")
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.yellow
            }

            ActionButton {
                label: qsTr("edit user…")
                enabledFlag: !ctl.busy && !window.showUserEditor
                onClicked: window.openUserEditor()
            }

            Text {
                text: ctl.busy ? qsTr("wait") : qsTr("1–4")
                font.family: theme.fontFamily
                font.pixelSize: 10
                color: theme.lighterBackground
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6

            Repeater {
                model: ctl.presets

                delegate: PresetRow {
                    Layout.fillWidth: true
                    name: modelData.name
                    summary: modelData.summary
                    current: modelData.name === ctl.preset
                    busy: ctl.busy
                    onPicked: window.pick(index)
                }
            }
        }

        // ------------------------------------------------------- meters + params
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 150
            spacing: 12

            // The meters: what the chain is doing to the audio going through it,
            // read from the file the plugin publishes (src/gui/meter.cpp).
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 330
                Layout.minimumWidth: 300
                Layout.minimumHeight: 220
                radius: Math.min(6, theme.radius)
                color: theme.darkBackground
                border.width: 1
                border.color: meter.live ? theme.accent : theme.lighterBackground

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            text: qsTr("meters")
                            font.family: theme.fontFamily
                            font.pixelSize: 12
                            font.bold: true
                            color: theme.brightForeground
                        }

                        Text {
                            text: meter.media === "mic" ? qsTr("microphone") : qsTr("output")
                            font.family: theme.fontFamily
                            font.pixelSize: 11
                            color: theme.muted
                        }

                        Item { Layout.fillWidth: true }

                        Rectangle {
                            radius: 2
                            color: "transparent"
                            border.width: 1
                            border.color: meter.live ? theme.green : theme.lighterBackground
                            implicitWidth: meterState.implicitWidth + 12
                            implicitHeight: 18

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
                                font.pixelSize: 10
                                color: meter.live ? theme.green : theme.muted
                            }
                        }
                    }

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

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        height: 1
                        color: theme.lighterBackground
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

                    Item { Layout.fillHeight: true }

                    // The verdict that would have caught a mis-wired config: the
                    // plugin publishes the parameters it is running, this compares
                    // them with the config file that was installed.
                    Text {
                        Layout.fillWidth: true
                        visible: meter.configPresent
                        text: !meter.configCompared
                              ? qsTr("config written — waiting for the chain to publish what it got")
                              : meter.configMatches
                                ? qsTr("config and the running chain agree")
                                : qsTr("config mismatch — ") + meter.configDetail
                        font.family: theme.fontFamily
                        font.pixelSize: 10
                        color: !meter.configCompared ? theme.muted
                             : meter.configMatches ? theme.green : theme.red
                        wrapMode: Text.WordWrap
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
                        font.pixelSize: 10
                        color: theme.muted
                        wrapMode: Text.WordWrap
                    }
                }
            }

            // The parameters of the preset that is selected.
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 80
                radius: Math.min(6, theme.radius)
                color: theme.darkBackground
                border.width: 1
                border.color: theme.lighterBackground

                Text {
                    anchors.fill: parent
                    anchors.margins: 10
                    text: ctl.params !== "" ? ctl.params
                                            : qsTr("speechfit binary not found — run `make install` in the repo")
                    font.family: "monospace"
                    font.pixelSize: 11
                    color: ctl.params !== "" ? theme.foreground : theme.muted
                    wrapMode: Text.WordWrap
                    verticalAlignment: Text.AlignTop
                }
            }
        }

        // ------------------------------------------------------------------- status
        RowLayout {
            id: statusBar
            Layout.fillWidth: true
            spacing: 14

            Text {
                text: ctl.busy
                      ? qsTr("running: a chain restart drops audio for about 2 s")
                      : ctl.scanning
                        ? qsTr("reading the state…")
                        : (ctl.lastResult !== "" ? ctl.lastResult : qsTr("idle"))
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: ctl.busy ? theme.yellow : theme.muted
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Text {
                text: qsTr("plugin ") + (ctl.pluginPresent ? qsTr("ok") : qsTr("missing"))
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: ctl.pluginPresent ? theme.green : theme.red
            }

            Text {
                text: qsTr("L log %1").arg(window.showLog ? "on" : "off")
                font.family: theme.fontFamily
                font.pixelSize: 11
                color: theme.lighterBackground
            }
        }
    }

    // ------------------------------------------------------------------------ log
    // A drawer over the bottom, not another row in the layout: the parameter pane
    // needs its full height, and a fixed window squeezed both panes into each
    // other when the log opened.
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
                    font.pixelSize: 11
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

                // Follow the tail only while the reader is already at the bottom,
                // so a command that lands while he is reading does not move it.
                function atEnd() {
                    return contentY + height >= contentHeight - 8
                }

                Connections {
                    target: ctl
                    function onLogChanged() {
                        // Flickable has no positionViewAtEnd() -- that is a
                        // ListView method -- so the tail is contentY itself.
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

    // ------------------------------------------------------- user preset editor
    UserPresetEditor { id: userEditor }
}
