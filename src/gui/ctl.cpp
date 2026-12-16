#include "ctl.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTextStream>

#include <algorithm>

namespace {

// Keep the log pane useful without letting one long afternoon of clicks grow it
// without bound.
constexpr int kMaxLogLines = 300;

QString resolveTool(const QString &override, const QString &environment,
                    const QString &installed, const QString &name)
{
    if (!override.isEmpty())
        return override;

    const QString fromEnvironment = qEnvironmentVariable(environment.toUtf8().constData());
    if (!fromEnvironment.isEmpty())
        return fromEnvironment;

    const QString inHome = QDir::homePath() + QStringLiteral("/.local/bin/") + installed;
    if (QFileInfo(inHome).isExecutable())
        return inHome;

    // A package install puts it in /usr/bin, which `make install` does not.
    const QString onPath = QStandardPaths::findExecutable(name);
    return onPath.isEmpty() ? inHome : onPath;
}

}  // namespace

Ctl::Ctl(const QString &ctlPath, const QString &binaryPath, QObject *parent)
    : QObject(parent),
      m_ctlPath(resolveTool(ctlPath, QStringLiteral("SPEECHFIT_CTL"),
                            QStringLiteral("speechfit-ctl"), QStringLiteral("speechfit-ctl"))),
      m_binPath(resolveTool(binaryPath, QStringLiteral("SPEECHFIT_BIN"),
                            QStringLiteral("speechfit"), QStringLiteral("speechfit")))
{
    m_proc.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_proc, &QProcess::readyReadStandardOutput, this, [this]() {
        const QString chunk = QString::fromUtf8(m_proc.readAll());
        if (!chunk.isEmpty())
            note(chunk.trimmed());
    });
    connect(&m_proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int exitCode, QProcess::ExitStatus status) {
                finished(exitCode, status != QProcess::NormalExit);
            });
    connect(&m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            // No `finished` follows a failed start: clearing the flag here is what
            // keeps one bad start from leaving every button dead for good.
            m_busy = false;
            m_lastResult = QStringLiteral("could not start %1").arg(m_ctlPath);
            note(m_lastResult);
            emit changed();
        }
    });

    // The read side: `status` only, and never in the way of the event loop.
    m_readProc.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_readProc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int, QProcess::ExitStatus) { readFinished(); });
    connect(&m_readProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_scanning = false;
            m_lastResult = QStringLiteral("could not run %1 status").arg(m_ctlPath);
            note(m_lastResult);
            emit changed();
        }
    });

    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this]() {
        if (!m_busy || m_proc.state() == QProcess::NotRunning)
            return;
        m_proc.kill();
        m_proc.waitForFinished(500);
        m_busy = false;
        m_lastResult = QStringLiteral("%1: no answer after %2 s, killed")
                           .arg(m_label)
                           .arg(timeoutMs() / 1000.0);
        note(m_lastResult);
        emit changed();
        refresh();
    });

    m_readWatchdog.setSingleShot(true);
    connect(&m_readWatchdog, &QTimer::timeout, this, [this]() {
        if (m_readProc.state() == QProcess::NotRunning)
            return;
        m_readProc.kill();
        m_readProc.waitForFinished(500);
        m_scanning = false;
        note(QStringLiteral("the state read did not answer; try again"));
        emit changed();
        if (m_rescanPending) {
            m_rescanPending = false;
            refresh();
        }
    });

    refresh();
}

Ctl::~Ctl()
{
    m_shuttingDown = true;
    m_watchdog.stop();
    m_readWatchdog.stop();
    // ~QProcess waits for the child, and that wait EMITS finished() — which would
    // run our handlers against half-destroyed members. Drop the connections first.
    m_proc.disconnect(this);
    m_readProc.disconnect(this);
    for (QProcess *proc : {&m_proc, &m_readProc}) {
        if (proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(500);
        }
    }
}

int Ctl::timeoutMs() const
{
    // Long enough for a chain restart (the script sleeps 1.5 s and moves streams
    // around), short enough that a wedged session cannot look like a dead window.
    bool ok = false;
    const int override = qEnvironmentVariableIntValue("SPEECHFIT_CTL_TIMEOUT_MS", &ok);
    return ok && override > 0 ? override : 20000;
}

QVariantMap Ctl::parseStatusText(const QString &text)
{
    QVariantMap status;
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0)
            continue;
        const QString key = line.left(colon).trimmed();
        const QString value = line.mid(colon + 1).trimmed();

        if (key == QLatin1String("plugin")) {
            status.insert(QStringLiteral("plugin"), value);
            status.insert(QStringLiteral("pluginPresent"), value != QLatin1String("MISSING")
                                                               && !value.isEmpty());
        } else if (key == QLatin1String("binary")) {
            status.insert(QStringLiteral("binary"), value);
            status.insert(QStringLiteral("binaryPresent"), value != QLatin1String("MISSING")
                                                               && !value.isEmpty());
        } else if (key == QLatin1String("conf")) {
            // One line carries both media: `sink=yes  mic=no`.
            status.insert(QStringLiteral("sinkInstalled"),
                          value.contains(QLatin1String("sink=yes")));
            status.insert(QStringLiteral("micInstalled"),
                          value.contains(QLatin1String("mic=yes")));
        } else if (key == QLatin1String("preset")) {
            status.insert(QStringLiteral("preset"), value);
        } else if (key == QLatin1String("nodes")) {
            status.insert(QStringLiteral("nodes"), value);
        } else if (key == QLatin1String("default")) {
            status.insert(QStringLiteral("defaultSink"), value);
        } else if (key == QLatin1String("routed")) {
            status.insert(QStringLiteral("routed"), value == QLatin1String("yes"));
        }
    }
    return status;
}

QVariantMap Ctl::parseUserValues(const QString &text)
{
    QVariantMap values;
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString value = line.mid(eq + 1).trimmed();
        if (!key.isEmpty() && !value.isEmpty())
            values.insert(key, value);
    }
    return values;
}

QStringList Ctl::savePresetArguments(const QString &name, const QVariantMap &values)
{
    // One row per flag the CLI already accepts, in the order the usage blurb
    // lists them. The key is the file's own key (src/speechfit_user.c), so the
    // editor's map keys need no second translation.
    static const QList<QPair<QString, QString>> flags = {
        {QStringLiteral("hpf"), QStringLiteral("--hpf")},
        {QStringLiteral("mud"), QStringLiteral("--mud")},
        {QStringLiteral("pres_hz"), QStringLiteral("--presence-hz")},
        {QStringLiteral("presence"), QStringLiteral("--presence")},
        {QStringLiteral("clarity"), QStringLiteral("--clarity")},
        {QStringLiteral("deess"), QStringLiteral("--deess")},
        {QStringLiteral("deess_thr"), QStringLiteral("--deess-thr")},
        {QStringLiteral("threshold"), QStringLiteral("--threshold")},
        {QStringLiteral("ratio"), QStringLiteral("--ratio")},
        {QStringLiteral("attack"), QStringLiteral("--attack")},
        {QStringLiteral("release"), QStringLiteral("--release")},
        {QStringLiteral("release_tail"), QStringLiteral("--release-tail")},
        {QStringLiteral("makeup"), QStringLiteral("--makeup")},
        {QStringLiteral("knee"), QStringLiteral("--knee")},
        {QStringLiteral("gate"), QStringLiteral("--gate")},
        {QStringLiteral("gate_ratio"), QStringLiteral("--gate-ratio")},
        {QStringLiteral("gate_range"), QStringLiteral("--gate-range")},
        {QStringLiteral("ceiling"), QStringLiteral("--ceiling")},
    };
    QStringList arguments = {QStringLiteral("--preset"),
                             name.isEmpty() ? QStringLiteral("user") : name};
    for (const auto &entry : flags) {
        const QVariant value = values.value(entry.first);
        if (!value.isValid())
            continue;
        const QString text = value.toString().trimmed();
        if (text.isEmpty())
            continue;
        arguments << entry.second << text;
    }
    arguments << QStringLiteral("--save-preset");
    return arguments;
}

QVariantList Ctl::parsePresetList(const QString &text)
{
    QVariantList presets;
    static const QRegularExpression re(QStringLiteral(R"re(^(\S+)\s{2,}(.*)$)re"));
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const auto match = re.match(line.trimmed());
        if (!match.hasMatch())
            continue;
        QVariantMap row;
        row.insert(QStringLiteral("name"), match.captured(1));
        row.insert(QStringLiteral("summary"), match.captured(2).trimmed());
        presets.append(row);
    }
    return presets;
}

QStringList Ctl::argumentsFor(const QString &action, const QString &preset)
{
    if (action == QLatin1String("on-sink"))
        return {QStringLiteral("on"), QStringLiteral("--preset"), preset,
                QStringLiteral("--media"), QStringLiteral("sink")};
    if (action == QLatin1String("on-mic"))
        return {QStringLiteral("on"), QStringLiteral("--preset"), preset,
                QStringLiteral("--media"), QStringLiteral("mic")};
    if (action == QLatin1String("off"))
        return {QStringLiteral("off")};
    if (action == QLatin1String("preset"))
        return {QStringLiteral("preset"), preset};
    if (action == QLatin1String("use"))
        return {QStringLiteral("use")};
    if (action == QLatin1String("unuse"))
        return {QStringLiteral("unuse")};
    if (action == QLatin1String("retarget"))
        return {QStringLiteral("retarget")};
    return {};
}

void Ctl::refresh()
{
    if (m_readProc.state() != QProcess::NotRunning) {
        // One read at a time, and coalesce the rest: the caller only ever wants
        // the *current* state.
        m_rescanPending = true;
        return;
    }
    if (!QFileInfo(m_ctlPath).isExecutable()) {
        if (m_pluginPresent || m_binaryPresent || m_sinkInstalled || m_micInstalled) {
            m_pluginPresent = m_binaryPresent = false;
            m_sinkInstalled = m_micInstalled = false;
            emit changed();
        }
        return;
    }

    m_scanning = true;
    // The read is one status call, so it gets half the command's patience.
    m_readWatchdog.start(qMax(1000, timeoutMs() / 2));
    emit changed();
    m_readProc.start(m_ctlPath, {QStringLiteral("status")});
}

void Ctl::readFinished()
{
    m_readWatchdog.stop();
    m_scanning = false;
    // Announce the transition before anything else: a one-shot caller (--status)
    // waits on this to know the first read has landed.
    emit changed();
    applyStatusText(QString::fromUtf8(m_readProc.readAll()));
    if (m_rescanPending) {
        m_rescanPending = false;
        refresh();
    }
}

void Ctl::applyStatusText(const QString &text)
{
    const QVariantMap status = parseStatusText(text);

    const QString plugin = status.value(QStringLiteral("plugin")).toString();
    const QString preset = status.value(QStringLiteral("preset")).toString();
    const QString defaultSink = status.value(QStringLiteral("defaultSink")).toString();
    const QString nodes = status.value(QStringLiteral("nodes")).toString();
    const bool pluginPresent = status.value(QStringLiteral("pluginPresent")).toBool();
    const bool binaryPresent = status.value(QStringLiteral("binaryPresent")).toBool();
    const bool sinkInstalled = status.value(QStringLiteral("sinkInstalled")).toBool();
    const bool micInstalled = status.value(QStringLiteral("micInstalled")).toBool();
    const bool routed = status.value(QStringLiteral("routed")).toBool();

    const bool different = plugin != m_plugin || preset != m_preset
                           || defaultSink != m_defaultSink || nodes != m_nodes
                           || pluginPresent != m_pluginPresent
                           || binaryPresent != m_binaryPresent
                           || sinkInstalled != m_sinkInstalled || micInstalled != m_micInstalled
                           || routed != m_routed;

    m_plugin = plugin;
    m_defaultSink = defaultSink;
    m_nodes = nodes;
    m_pluginPresent = pluginPresent;
    m_binaryPresent = binaryPresent;
    m_sinkInstalled = sinkInstalled;
    m_micInstalled = micInstalled;
    m_routed = routed;

    // The stored preset is the script's, but the parameter dump belongs to
    // whichever preset is current -- and on the first read `m_params` is empty
    // even when the preset itself did not change (the default is `speech`), which
    // is exactly the case that left the pane blank.
    bool presetChanged = false;
    if (!preset.isEmpty() && preset != QLatin1String("(unset)") && preset != m_preset) {
        m_preset = preset;
        presetChanged = true;
    }

    // Both of these run the CLI, which touches no session state and answers at
    // once: only the ctl script can block on a restarting PipeWire.
    if (m_presets.isEmpty())
        loadPresets();
    if (presetChanged || m_params.isEmpty())
        loadParams();

    // Every read lands in the log: it is the only place that shows the whole
    // story of a command (what it printed, then what the system actually says).
    QStringList chains;
    if (m_sinkInstalled)
        chains << QStringLiteral("output");
    if (m_micInstalled)
        chains << QStringLiteral("mic");
    note(QStringLiteral("state: %1 · preset %2 · routed %3 · default %4")
             .arg(chains.isEmpty() ? QStringLiteral("chain off") : chains.join(QLatin1Char('+')),
                  m_preset, m_routed ? QStringLiteral("yes") : QStringLiteral("no"),
                  m_defaultSink.isEmpty() ? QStringLiteral("(none)") : m_defaultSink));

    if (different)
        emit changed();
}

void Ctl::loadPresets()
{
    QVariantList presets;
    if (QFileInfo(m_binPath).isExecutable()) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(m_binPath, {QStringLiteral("--list")});
        if (proc.waitForFinished(5000))
            presets = parsePresetList(QString::fromUtf8(proc.readAll()));
    }
    if (presets.isEmpty()) {
        // The binary is not installed yet; the presets are baked into it, so
        // naming them here keeps the window usable before `make install`.
        const QList<QPair<QString, QString>> fallback = {
            {QStringLiteral("speech"), QStringLiteral("default: spoken word, videos, lectures")},
            {QStringLiteral("call"), QStringLiteral("aggressive: voice calls, conferencing, quiet mic")},
            {QStringLiteral("gentle"), QStringLiteral("transparent: light touch, keeps natural dynamics")},
            {QStringLiteral("noisy"), QStringLiteral("noisy room: stronger gate, more compression")},
            {QStringLiteral("la2a"), QStringLiteral("LA-2A leveler: 3:1, 10 ms, 60 ms + 1.5 s two-stage release")},
            {QStringLiteral("1176"), QStringLiteral("1176LN FET: 4:1, 100 us attack, program-dependent release")},
            {QStringLiteral("cl1b"), QStringLiteral("CL 1B opto/tube: 2.5:1, 60 ms attack, 2.5 s release")},
            {QStringLiteral("user"), QStringLiteral("your own settings: edit in the window or with --save-user")},
        };
        for (const auto &entry : fallback) {
            QVariantMap row;
            row.insert(QStringLiteral("name"), entry.first);
            row.insert(QStringLiteral("summary"), entry.second);
            presets.append(row);
        }
    }
    m_presets = presets;
    emit presetsChanged();
}

void Ctl::loadParams()
{
    QString params;
    if (QFileInfo(m_binPath).isExecutable()) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(m_binPath,
                   {QStringLiteral("--preset"), m_preset, QStringLiteral("--params")});
        if (proc.waitForFinished(5000))
            params = QString::fromUtf8(proc.readAll()).trimmed();
    }
    if (params != m_params) {
        m_params = params;
        emit paramsChanged();
    }
}

void Ctl::start(const QStringList &arguments, const QString &label)
{
    if (arguments.isEmpty()) {
        note(QStringLiteral("nothing to run"));
        return;
    }
    if (m_busy) {
        note(QStringLiteral("still running the previous command"));
        return;
    }
    if (!QFileInfo(m_ctlPath).isExecutable()) {
        m_lastResult = QStringLiteral("speechfit-ctl not found (%1) — run `make install`")
                           .arg(m_ctlPath);
        note(m_lastResult);
        emit changed();
        return;
    }

    m_label = label;
    m_busy = true;
    note(QStringLiteral("$ speechfit-ctl %1").arg(arguments.join(QLatin1Char(' '))));
    emit changed();
    m_proc.start(m_ctlPath, arguments);
    // A command that never returns must not leave every control dead, so it gets
    // killed and reported instead.
    m_watchdog.start(timeoutMs());
}

void Ctl::finished(int exitCode, bool crashed)
{
    if (m_shuttingDown)
        return;
    m_watchdog.stop();
    m_busy = false;
    if (crashed)
        m_lastResult = QStringLiteral("%1: the command died").arg(m_label);
    else if (exitCode != 0)
        m_lastResult = QStringLiteral("%1: failed (rc %2)").arg(m_label).arg(exitCode);
    else
        m_lastResult = QStringLiteral("%1: done").arg(m_label);
    note(m_lastResult);
    emit changed();
    // The chain state is exactly what the command changed, so read it back rather
    // than assuming it worked.
    refresh();
}

void Ctl::note(const QString &line)
{
    if (line.isEmpty())
        return;
    QStringList lines = m_log.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QStringList added = line.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &entry : added)
        lines.append(entry);
    while (lines.size() > kMaxLogLines)
        lines.removeFirst();
    m_log = lines.join(QLatin1Char('\n'));
    emit logChanged();
}

void Ctl::clearLog()
{
    m_log.clear();
    emit logChanged();
}

void Ctl::selectPreset(const QString &name)
{
    if (name.isEmpty())
        return;
    m_preset = name;
    loadParams();
    emit changed();
    // The script stores the name and, when a chain is installed, rewrites its
    // config and restarts PipeWire so the change is audible immediately.
    start(argumentsFor(QStringLiteral("preset"), name),
          QStringLiteral("switching to preset %1").arg(name));
}

QVariantMap Ctl::userValues()
{
    QVariantMap values;
    if (QFileInfo(m_binPath).isExecutable()) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(m_binPath, {QStringLiteral("--get-user")});
        if (proc.waitForFinished(5000))
            values = parseUserValues(QString::fromUtf8(proc.readAll()));
    }
    return values;
}

QVariantMap Ctl::presetValues(const QString &name)
{
    QVariantMap values;
    if (QFileInfo(m_binPath).isExecutable()) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(m_binPath, {QStringLiteral("--preset"), name,
                               QStringLiteral("--get-values")});
        if (proc.waitForFinished(5000))
            values = parseUserValues(QString::fromUtf8(proc.readAll()));
    }
    return values;
}

bool Ctl::savePreset(const QString &name, const QVariantMap &values)
{
    const QString preset = name.isEmpty() ? QStringLiteral("user") : name;
    if (!QFileInfo(m_binPath).isExecutable()) {
        m_lastResult = QStringLiteral("speechfit not found (%1) — run `make install`")
                           .arg(m_binPath);
        note(m_lastResult);
        emit changed();
        return false;
    }

    const QStringList arguments = savePresetArguments(preset, values);
    note(QStringLiteral("$ speechfit %1").arg(arguments.join(QLatin1Char(' '))));
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(m_binPath, arguments);
    if (!proc.waitForFinished(5000)) {
        proc.kill();
        proc.waitForFinished(500);
        m_lastResult = QStringLiteral("saving preset %1 did not answer").arg(preset);
        note(m_lastResult);
        emit changed();
        return false;
    }
    const QString output = QString::fromUtf8(proc.readAll()).trimmed();
    if (!output.isEmpty())
        note(output);
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        m_lastResult = QStringLiteral("saving preset %1 failed: %2")
                           .arg(preset, output.isEmpty() ? QStringLiteral("rc %1").arg(proc.exitCode())
                                                         : output);
        note(m_lastResult);
        emit changed();
        return false;
    }

    m_lastResult = QStringLiteral("preset %1 saved").arg(preset);
    note(m_lastResult);
    // The parameter pane shows the selected preset, which may be this one.
    loadParams();
    emit changed();
    // If this preset is what the live chain is running, rewrite its config so
    // the edit is audible at once; otherwise it takes effect when it is picked.
    if (m_preset == preset && (m_sinkInstalled || m_micInstalled)) {
        if (!m_busy)
            start(argumentsFor(QStringLiteral("preset"), preset),
                  QStringLiteral("applying the edited preset %1").arg(preset));
    }
    return true;
}

bool Ctl::resetPreset(const QString &name)
{
    const QString preset = name.isEmpty() ? QStringLiteral("user") : name;
    if (!QFileInfo(m_binPath).isExecutable()) {
        m_lastResult = QStringLiteral("speechfit not found (%1) — run `make install`")
                           .arg(m_binPath);
        note(m_lastResult);
        emit changed();
        return false;
    }
    const QStringList arguments = {QStringLiteral("--preset"), preset,
                                   QStringLiteral("--reset-preset")};
    note(QStringLiteral("$ speechfit %1").arg(arguments.join(QLatin1Char(' '))));
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(m_binPath, arguments);
    if (!proc.waitForFinished(5000)) {
        proc.kill();
        proc.waitForFinished(500);
        m_lastResult = QStringLiteral("resetting preset %1 did not answer").arg(preset);
        note(m_lastResult);
        emit changed();
        return false;
    }
    const QString output = QString::fromUtf8(proc.readAll()).trimmed();
    if (!output.isEmpty())
        note(output);
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        m_lastResult = QStringLiteral("resetting preset %1 failed: %2")
                           .arg(preset, output.isEmpty() ? QStringLiteral("rc %1").arg(proc.exitCode())
                                                         : output);
        note(m_lastResult);
        emit changed();
        return false;
    }
    m_lastResult = QStringLiteral("preset %1 reset").arg(preset);
    note(m_lastResult);
    loadParams();
    emit changed();
    if (m_preset == preset && (m_sinkInstalled || m_micInstalled)) {
        if (!m_busy)
            start(argumentsFor(QStringLiteral("preset"), preset),
                  QStringLiteral("applying the reset preset %1").arg(preset));
    }
    return true;
}

void Ctl::enableOutput()
{
    start(argumentsFor(QStringLiteral("on-sink"), m_preset),
          QStringLiteral("enabling the output chain"));
}

void Ctl::enableMicrophone()
{
    start(argumentsFor(QStringLiteral("on-mic"), m_preset),
          QStringLiteral("enabling the microphone chain"));
}

void Ctl::disableAll()
{
    start(argumentsFor(QStringLiteral("off"), m_preset), QStringLiteral("removing the chain"));
}

void Ctl::routeToChain()
{
    start(argumentsFor(QStringLiteral("use"), m_preset), QStringLiteral("routing audio"));
}

void Ctl::routeToHardware()
{
    start(argumentsFor(QStringLiteral("unuse"), m_preset), QStringLiteral("routing to hardware"));
}

void Ctl::retarget()
{
    start(argumentsFor(QStringLiteral("retarget"), m_preset),
          QStringLiteral("re-pointing at the current sink"));
}
