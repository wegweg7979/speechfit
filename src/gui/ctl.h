// The whole GUI backend: it shells out to speechfit-ctl (the same script the
// terminal uses) and to speechfit (for the preset list and the per-preset
// parameter dump). Nothing here talks to PipeWire directly, so the window can
// never disagree with the command line about what is enabled.
#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Ctl : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString script READ script CONSTANT)
    Q_PROPERTY(QString binary READ binary CONSTANT)
    Q_PROPERTY(QString preset READ preset NOTIFY changed)
    Q_PROPERTY(QVariantList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString params READ params NOTIFY paramsChanged)
    Q_PROPERTY(QString logText READ logText NOTIFY logChanged)
    Q_PROPERTY(QString lastResult READ lastResult NOTIFY changed)

    // One per media: the ctl script keeps two independent chain configs.
    Q_PROPERTY(bool sinkInstalled READ sinkInstalled NOTIFY changed)
    Q_PROPERTY(bool micInstalled READ micInstalled NOTIFY changed)
    Q_PROPERTY(bool routed READ routed NOTIFY changed)
    Q_PROPERTY(QString defaultSink READ defaultSink NOTIFY changed)
    Q_PROPERTY(QString nodes READ nodes NOTIFY changed)
    Q_PROPERTY(QString pluginPath READ pluginPath NOTIFY changed)
    Q_PROPERTY(bool pluginPresent READ pluginPresent NOTIFY changed)
    Q_PROPERTY(bool binaryPresent READ binaryPresent NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool scanning READ scanning NOTIFY changed)
    // Device pickers (like huruamp's in/out selectors): input/output for the
    // sink chain, mic input for the mic chain. Labels are descriptions from
    // `speechfit-ctl sources|sinks`; inputs[0] is the "system" pseudo-entry.
    Q_PROPERTY(QStringList inputLabels READ inputLabels NOTIFY changed)
    Q_PROPERTY(QStringList outputLabels READ outputLabels NOTIFY changed)
    Q_PROPERTY(QStringList micLabels READ micLabels NOTIFY changed)
    Q_PROPERTY(QString input READ input NOTIFY changed)
    Q_PROPERTY(QString output READ output NOTIFY changed)
    Q_PROPERTY(QString micInput READ micInput NOTIFY changed)
    // The raw device names the pickers act on, and the indices derived from
    // them. Binding a ComboBox's currentIndex to a label is both ambiguous (two
    // devices can share a description) and dead after the widget writes it
    // itself, so the QML binds an index computed from the raw name.
    Q_PROPERTY(QString inputRaw NOTIFY changed)
    Q_PROPERTY(int inputIndex READ inputIndex NOTIFY changed)
    Q_PROPERTY(int outputIndex READ outputIndex NOTIFY changed)
    Q_PROPERTY(int micIndex READ micIndex NOTIFY changed)
    Q_PROPERTY(bool chainBypassed READ chainBypassed NOTIFY changed)
    // When the rack (hururack) has a speechfit_stereo slot, the window drives
    // that slot and the rack's chain instead of speechfit's own sink config.
    Q_PROPERTY(bool racked READ racked NOTIFY changed)
    Q_PROPERTY(int rackSlot READ rackSlot NOTIFY changed)

public:
    explicit Ctl(const QString &ctlPath = {}, const QString &binaryPath = {},
                 QObject *parent = nullptr);
    ~Ctl() override;

    QString script() const { return m_ctlPath; }
    QString binary() const { return m_binPath; }
    QString preset() const { return m_preset; }
    QVariantList presets() const { return m_presets; }
    QString params() const { return m_params; }
    QString logText() const { return m_log; }
    QString lastResult() const { return m_lastResult; }
    bool sinkInstalled() const { return m_sinkInstalled; }
    bool micInstalled() const { return m_micInstalled; }
    bool routed() const { return m_routed; }
    QString defaultSink() const { return m_defaultSink; }
    QString nodes() const { return m_nodes; }
    QString pluginPath() const { return m_plugin; }
    bool pluginPresent() const { return m_pluginPresent; }
    bool binaryPresent() const { return m_binaryPresent; }
    bool busy() const { return m_busy; }
    bool scanning() const { return m_scanning; }
    QStringList inputLabels() const { return m_inputLabels; }
    QStringList outputLabels() const { return m_outputLabels; }
    QStringList micLabels() const { return m_micLabels; }
    QString input() const
    {
        const int i = m_inputRaws.indexOf(m_inputRaw);
        return i >= 0 ? m_inputLabels.value(i) : m_inputRaw;
    }
    QString output() const
    {
        const int i = m_outputRaws.indexOf(m_outputRaw);
        if (i >= 0) return m_outputLabels.value(i);
        return m_outputRaw.isEmpty() ? QStringLiteral("(unset)") : m_outputRaw;
    }
    QString micInput() const
    {
        const int i = m_micRaws.indexOf(m_micRaw);
        return i >= 0 ? m_micLabels.value(i) : m_micRaw;
    }
    QString inputRaw() const { return m_inputRaw; }
    int inputIndex() const { return qMax(0, m_inputRaws.indexOf(m_inputRaw)); }
    int outputIndex() const { return qMax(0, m_outputRaws.indexOf(m_outputRaw)); }
    int micIndex() const { return qMax(0, m_micRaws.indexOf(m_micRaw)); }
    bool chainBypassed() const { return m_chainBypassed; }
    bool racked() const { return m_racked; }
    int rackSlot() const { return m_rackSlot; }

    // Re-read `speechfit-ctl status` and the preset list. Cheap enough to call
    // on every window focus; the mutations below call it when they finish.
    //
    // Asynchronous on purpose: the script talks to PipeWire through wpctl/pactl,
    // and those block for as long as the session takes to answer -- which is
    // exactly when the chain is restarting. A blocking read there freezes the
    // window for as long as the audio server is away, and the window looks dead.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectPreset(const QString &name);
    // The user preset's effective values (`speechfit --get-user`) and the one
    // way to write them (`speechfit --preset user … --save-user`). Saving goes
    // through the CLI, which owns the keys and the ranges, so the window and the
    // terminal can never disagree about what a valid user preset is.
    Q_INVOKABLE QVariantMap userValues();
    // Any preset's effective values (`speechfit --preset NAME --get-values`).
    Q_INVOKABLE QVariantMap presetValues(const QString &name);
    // Save the controls' values as the preset's stored adjustment (the `user`
    // file for `user`, presets/<name>.preset for a built-in) and reset them to
    // the built-in values. Saving the preset the live chain runs re-applies it.
    Q_INVOKABLE bool savePreset(const QString &name, const QVariantMap &values);
    Q_INVOKABLE bool resetPreset(const QString &name);
    Q_INVOKABLE void enableOutput();
    Q_INVOKABLE void enableMicrophone();
    Q_INVOKABLE void disableAll();
    Q_INVOKABLE void routeToChain();
    Q_INVOKABLE void routeToHardware();
    Q_INVOKABLE void retarget();
    Q_INVOKABLE void clearLog();
    Q_INVOKABLE void setInputIndex(int index);
    Q_INVOKABLE void setOutputIndex(int index);
    Q_INVOKABLE void setMicInputIndex(int index);
    Q_INVOKABLE void refreshDevices();

    // `plugin:   /path` — the status blurb is flat `key:   value` lines, which is
    // also what the tests feed in.
    static QVariantMap parseStatusText(const QString &text);
    // `speech  default: spoken word, videos, lectures` — name, at least two
    // spaces, summary.
    static QVariantList parsePresetList(const QString &text);
    // The argv for each action, so the tests can pin the exact command the
    // window runs without executing anything.
    static QStringList argumentsFor(const QString &action, const QString &preset);
    // `hpf = 132` lines from --get-user into a key -> text map, and the argv
    // that writes those keys back through the CLI's own flags.
    static QVariantMap parseUserValues(const QString &text);
    static QStringList savePresetArguments(const QString &name, const QVariantMap &values);

signals:
    void changed();
    void presetsChanged();
    void paramsChanged();
    void logChanged();

private:
    void start(const QStringList &arguments, const QString &label);
    void startWith(const QString &program, const QString &shown,
                   const QStringList &arguments, const QString &label);
    void startRack(const QStringList &arguments, const QString &label);
    bool probeRack();
    bool applyPresetToRack(const QString &name, const QString &label, bool reload);
    bool publishLive(const QString &name);
    void saveRackPreset(const QString &name);
    void loadRackPreset();
    QString rackPresetPath() const;
    QString micConfPath() const;
    void finished(int exitCode, bool crashed);
    void readFinished();
    void startDeviceFetch(bool sources);
    void parseDevices(bool sources, const QString &out);
    void applyStatusText(const QString &text);
    void note(const QString &line);
    void loadPresets();
    void loadParams();
    int timeoutMs() const;

    QString m_ctlPath;
    QString m_binPath;
    QString m_rackCtlPath;
    QString m_rackBinPath;
    QProcess m_proc;
    QProcess m_readProc;
    QTimer m_watchdog;
    QTimer m_readWatchdog;
    QString m_label;

    QString m_preset = QStringLiteral("speech");
    QVariantList m_presets;
    QString m_params;
    QString m_log;
    QString m_lastResult;
    QString m_plugin;
    QString m_defaultSink;
    QString m_nodes;
    bool m_pluginPresent = false;
    bool m_binaryPresent = false;
    bool m_sinkInstalled = false;
    bool m_micInstalled = false;
    bool m_routed = false;
    bool m_busy = false;
    bool m_scanning = false;
    bool m_racked = false;
    int m_rackSlot = -1;
    QStringList m_inputRaws{QStringLiteral("system")};
    QStringList m_inputLabels{QStringLiteral("System audio (speechfit.sink)")};
    QStringList m_outputRaws;
    QStringList m_outputLabels;
    QStringList m_micRaws;
    QStringList m_micLabels;
    QString m_inputRaw = QStringLiteral("system");
    QString m_outputRaw;
    QString m_micRaw;
    bool m_chainBypassed = false;
    QProcess *m_devProc = nullptr;
    bool m_rackPresetLoaded = false;
    bool m_rescanPending = false;
    bool m_shuttingDown = false;
};
