// The whole GUI backend: it shells out to speechfit-ctl (the same script the
// terminal uses) and to speechfit (for the preset list and the per-preset
// parameter dump). Nothing here talks to PipeWire directly, so the window can
// never disagree with the command line about what is enabled.
#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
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

    // Re-read `speechfit-ctl status` and the preset list. Cheap enough to call
    // on every window focus; the mutations below call it when they finish.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void selectPreset(const QString &name);
    Q_INVOKABLE void enableOutput();
    Q_INVOKABLE void enableMicrophone();
    Q_INVOKABLE void disableAll();
    Q_INVOKABLE void routeToChain();
    Q_INVOKABLE void routeToHardware();
    Q_INVOKABLE void retarget();
    Q_INVOKABLE void clearLog();

    // `plugin:   /path` — the status blurb is flat `key:   value` lines, which is
    // also what the tests feed in.
    static QVariantMap parseStatusText(const QString &text);
    // `speech  default: spoken word, videos, lectures` — name, at least two
    // spaces, summary.
    static QVariantList parsePresetList(const QString &text);
    // The argv for each action, so the tests can pin the exact command the
    // window runs without executing anything.
    static QStringList argumentsFor(const QString &action, const QString &preset);

signals:
    void changed();
    void presetsChanged();
    void paramsChanged();
    void logChanged();

private:
    void start(const QStringList &arguments, const QString &label);
    void finished(int exitCode, bool crashed);
    void note(const QString &line);
    void loadPresets();
    void loadParams();
    QString runSync(const QStringList &arguments, int *exitCode = nullptr) const;

    QString m_ctlPath;
    QString m_binPath;
    QProcess m_proc;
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
    bool m_shuttingDown = false;
};
