// The window's decisions live in Ctl, and every one of them is fed text that a
// real `speechfit-ctl status` printed, or arithmetic on that text. These tests
// hold both halves: the parsers against captured output, and the command path
// against a stub script -- so nothing here can restart the user's PipeWire.

#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "ctl.h"
#include "meter.h"

namespace {

// Verbatim from this box, one chain configured for the sink and idle.
const char *kStatusOff = R"(plugin:   /var/home/dan/.local/lib/ladspa/speechfit.so
binary:   /var/home/dan/.local/bin/speechfit
conf:     sink=yes  mic=no
preset:   speech
nodes:    
default:  alsa_output.usb-Focusrite_Scarlett_2i2_USB_Y89U725253DB21-00.analog-stereo
routed:   no
)";

// The same script with both chains live -- the shape its own printf lines
// produce once the nodes exist.
const char *kStatusOn = R"(plugin:   /home/dan/.local/lib/ladspa/speechfit.so
binary:   /home/dan/.local/bin/speechfit
conf:     sink=yes  mic=yes
preset:   call
target:   alsa_output.pci.hw-speakers
input:    alsa_input.pci.hw-mic
bypassed: yes
micinput: alsa_input.pci.usb-mic
nodes:    speechfit.sink speechfit.mic 
default:  speechfit.sink
routed:   yes
)";

// Verbatim from `speechfit --list` (name, at least two spaces, then the
// one-line description).
const char *kPresetList = R"(speech  default: spoken word, videos, lectures
call    aggressive: voice calls, conferencing, quiet mic
gentle  transparent: light touch, keeps natural dynamics
noisy   noisy room: stronger gate, more compression
)";

// Verbatim from `speechfit --preset speech --params`.
const char *kParamsSpeech = R"(preset          speech  (default: spoken word, videos, lectures)
highpass        85 Hz  (4th order)
mid cut         -2.0 dB @ 240 Hz
presence        +3.5 dB @ 2800 Hz
clarity         +2.0 dB @ 5500 Hz
de-esser        up to 5.0 dB @ 6500 Hz, threshold -30 dB
compressor      -22 dBFS RMS, 3.0:1, 8.0/120 ms, knee 6.0, makeup 6.0 dB
expander        -55 dBFS, 1.5:1, range -18 dB
limiter         -1.5 dBFS ceiling, 5 ms look-ahead
)";

// A stand-in for `speechfit` itself: the preset list and the parameter dump.
QString stubBinary(const QTemporaryDir &dir)
{
    const QString path = dir.filePath(QStringLiteral("speechfit"));
    const QString cliCalls = dir.filePath(QStringLiteral("cli-calls.log"));
    const QString body =
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %4\n"
                       "case \"$*\" in\n"
                       "  --list) cat <<'EOF'\n%1EOF\n    ;;\n"
                       "  *--params*) cat <<'EOF'\n%2EOF\n    ;;\n"
                       "  *--get-values*) cat <<'EOF'\n%3EOF\n    ;;\n"
                       "  *--live*) echo 'live: applied preset to /tmp/speechfit.shared' ;;\n"
                       "esac\n")
            .arg(QString::fromUtf8(kPresetList), QString::fromUtf8(kParamsSpeech),
                 QStringLiteral("hpf = 85\nmud = -2.0\npres_hz = 2800\npresence = 3.5\n"
                                "clarity = 2.0\ndeess = 5.0\ndeess_thr = -30.0\n"
                                "threshold = -22.0\nratio = 3.00\nattack = 8.0\n"
                                "release = 120\nrelease_tail = 0\nmakeup = 6.0\n"
                                "knee = 6.0\ngate = -55\ngate_ratio = 1.50\n"
                                "gate_range = 18\nceiling = -1.5\n"),
                 cliCalls);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return {};
    file.write(body.toUtf8());
    file.close();
    file.setPermissions(file.permissions() | QFile::ExeOwner);
    return path;
}

// A stand-in for bin/speechfit-ctl that records every call and keeps the preset
// in a state file, exactly as the real script does. Without that state the stub
// would report `speech` after `preset call` and hide a real bug in the app.
QString stubCtl(const QTemporaryDir &dir, QString *callsPath)
{
    const QString calls = dir.filePath(QStringLiteral("calls.log"));
    const QString state = dir.filePath(QStringLiteral("state.preset"));
    const QString path = dir.filePath(QStringLiteral("speechfit-ctl"));

    const QString body =
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "preset=$(cat %2 2>/dev/null || echo speech)\n"
                       "case \"$1\" in\n"
                       "  preset) echo \"$2\" > %2 ;;\n"
                       "esac\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo 'plugin:   /var/home/dan/.local/lib/ladspa/speechfit.so'\n"
                       "    echo 'binary:   /var/home/dan/.local/bin/speechfit'\n"
                       "    echo 'conf:     sink=yes  mic=no'\n"
                       "    echo \"preset:   $preset\"\n"
                       "    echo 'target:   dryrun.sink'\n"
                       "    inp=$(cat %2.input 2>/dev/null || echo system)\n"
                       "    [ -f %2.gone ] && inp=alsa_input.gone\n"
                       "    echo \"input:    $inp\"\n"
                       "    echo 'bypassed: no'\n"
                       "    echo 'micinput: alsa_input.stub-mic'\n"
                       "    echo 'nodes:    '\n"
                       "    echo 'default:  alsa_output.usb-Focusrite_Scarlett_2i2_USB_Y89U725253DB21-00.analog-stereo'\n"
                       "    echo 'routed:   no'\n"
                       "    ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\nalsa_output.pci.hw-speakers.monitor\\tMonitor of Built-in Speakers\\n' ;;\n"
                       "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
                       "  input) echo \"$2\" > %2.input; echo \"input -> $2\" ;;\n"
                       "  output) echo \"output -> $2\" ;;\n"
                       "  *) echo \"stub: $*\" ;;\n"
                       "esac\n")
            .arg(calls, state);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return {};
    file.write(body.toUtf8());
    file.close();
    file.setPermissions(file.permissions() | QFile::ExeOwner);

    if (callsPath)
        *callsPath = calls;
    return path;
}

QStringList recordedCalls(const QString &callsPath)
{
    QFile calls(callsPath);
    if (!calls.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(calls.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

// A meter file exactly as the plugin writes it: the same struct the DSP core
// publishes, so the test cannot agree with a layout that has drifted.
void writeMeterFile(const QString &path, quint32 seq, int active, double inPeakDb,
                    double compAvgDb, double limiterPeakDb)
{
    SfMeter meter{};
    meter.magic = SF_METER_MAGIC;
    meter.seq = seq;
    meter.active = active;
    meter.ch = 2;
    meter.fs = 48000;
    meter.in_peak_db = static_cast<float>(inPeakDb);
    meter.in_rms_db = static_cast<float>(inPeakDb - 3.0);
    meter.out_peak_db = static_cast<float>(inPeakDb - 9.0);
    meter.out_rms_db = static_cast<float>(inPeakDb - 12.0);
    meter.gate_avg_db = -0.2f;
    meter.gate_peak_db = -17.7f;
    meter.comp_avg_db = static_cast<float>(compAvgDb);
    meter.comp_peak_db = static_cast<float>(compAvgDb - 1.3);
    meter.comp_makeup_db = 6.0f;
    meter.deess_avg_db = 1.5f;
    meter.deess_peak_db = 2.5f;
    meter.lim_avg_db = static_cast<float>(limiterPeakDb);
    meter.lim_peak_db = static_cast<float>(limiterPeakDb);
    meter.comp_thresh_db = -22.0f;
    meter.gate_thresh_db = -55.0f;
    meter.lim_ceiling_db = -1.5f;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(reinterpret_cast<const char *>(&meter), sizeof(meter));
    file.close();
}


// The state read is asynchronous (a blocking one freezes the window while the
// session is restarting), so every test waits for the first read to land before
// looking at the values.
void waitForScan(const Ctl &ctl)
{
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
}

// A stub whose `preset` hangs: something to be killed by the watchdog.
QString stubHungPreset(const QTemporaryDir &dir, QString *callsPath)
{
    const QString calls = dir.filePath(QStringLiteral("calls.log"));
    const QString path = dir.filePath(QStringLiteral("speechfit-ctl"));
    const QString body =
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$1\" in\n"
                       "  status) echo 'plugin:   /x.so'; echo 'binary:   /x'; "
                       "echo 'conf:     sink=no  mic=no'; echo 'preset:   speech'; "
                       "echo 'nodes:    '; echo 'default:  none'; echo 'routed:   no' ;;\n"
                       "  preset) sleep 3 ;;\n"
                       "esac\n")
            .arg(calls);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return {};
    file.write(body.toUtf8());
    file.close();
    file.setPermissions(file.permissions() | QFile::ExeOwner);
    if (callsPath)
        *callsPath = calls;
    return path;
}

// Writes an executable stub with whatever body a test needs.
QString writeScript(const QString &directory, const QString &name, const QString &body)
{
    const QString path = directory + QLatin1Char('/') + name;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return {};
    file.write(body.toUtf8());
    file.close();
    file.setPermissions(file.permissions() | QFile::ExeOwner);
    return path;
}

// Whole file as text, for the checks that look at what a command wrote.
QString readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

// Walk up from the test binary looking for the repository: the integration test
// below runs the real speechfit-ctl, which lives there.
QString repoRoot()
{
    QDir dir(QCoreApplication::applicationDirPath());
    for (int up = 0; up < 6; up++) {
        if (QFile::exists(dir.filePath(QStringLiteral("bin/speechfit-ctl"))))
            return dir.absolutePath();
        if (!dir.cdUp())
            break;
    }
    return {};
}

}  // namespace

class GuiTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void statusOfAnIdleChain();
    void statusOfBothChainsLive();
    void statusOfAMissingInstall();
    void presetListIsNameAndSummary();
    void presetListIgnoresProse();
    void argvPerAction();
    void enableOutputUsesTheSelectedPreset();
    void paramsLoadOnTheFirstRead();
    void refreshReadsTheStatusOfAStub();
    void mutationRunsTheStubWithoutTouchingPipeWire();
    void presetsFallBackWhenTheBinaryIsMissing();
    void meterReadsWhatThePluginPublished();
    void meterFollowsUpdatesAndStalls();
    void meterSaysWhenThereIsNoChain();
    void meterNamesItsFilePerChainClass();
    void meterLivenessWindow();
    void meterComparesTheChainWithItsConfig();
    void meterWaitsForAChainBeforeJudgingItsConfig();
    void userValuesAreParsedFromKeyValueLines();
    void saveUserPresetSendsEveryFlagAndAppliesItWhenCurrent();
    void saveUserPresetReportsTheCliError();
    void builtInPresetSavesAndResetsThroughItsOverride();
    void theRealCtlScriptAcceptsWhatTheWindowSends();
    void aSlowReadDoesNotBlockTheWindow();
    void aHungCommandIsKilledAndReported();
    void rackModeDrivesTheRackSlot();
};

void GuiTests::statusOfAnIdleChain()
{
    const QVariantMap status = Ctl::parseStatusText(QString::fromUtf8(kStatusOff));

    QVERIFY(status.value(QStringLiteral("pluginPresent")).toBool());
    QVERIFY(status.value(QStringLiteral("binaryPresent")).toBool());
    QCOMPARE(status.value(QStringLiteral("plugin")).toString(),
             QStringLiteral("/var/home/dan/.local/lib/ladspa/speechfit.so"));
    // `sink=yes  mic=no` is one line carrying two answers.
    QVERIFY(status.value(QStringLiteral("sinkInstalled")).toBool());
    QVERIFY(!status.value(QStringLiteral("micInstalled")).toBool());
    QCOMPARE(status.value(QStringLiteral("preset")).toString(), QStringLiteral("speech"));
    QCOMPARE(status.value(QStringLiteral("nodes")).toString(), QString());
    QVERIFY(!status.value(QStringLiteral("routed")).toBool());
    QCOMPARE(status.value(QStringLiteral("defaultSink")).toString(),
             QStringLiteral("alsa_output.usb-Focusrite_Scarlett_2i2_USB_Y89U725253DB21-00"
                            ".analog-stereo"));
}

void GuiTests::statusOfBothChainsLive()
{
    const QVariantMap status = Ctl::parseStatusText(QString::fromUtf8(kStatusOn));

    QVERIFY(status.value(QStringLiteral("sinkInstalled")).toBool());
    QVERIFY(status.value(QStringLiteral("micInstalled")).toBool());
    QVERIFY(status.value(QStringLiteral("routed")).toBool());
    QCOMPARE(status.value(QStringLiteral("preset")).toString(), QStringLiteral("call"));
    QCOMPARE(status.value(QStringLiteral("defaultSink")).toString(),
             QStringLiteral("speechfit.sink"));
    QVERIFY(status.value(QStringLiteral("nodes")).toString().contains(
        QStringLiteral("speechfit.sink")));
    QVERIFY(status.value(QStringLiteral("nodes")).toString().contains(
        QStringLiteral("speechfit.mic")));
    QCOMPARE(status.value(QStringLiteral("target")).toString(),
             QStringLiteral("alsa_output.pci.hw-speakers"));
    QCOMPARE(status.value(QStringLiteral("input")).toString(),
             QStringLiteral("alsa_input.pci.hw-mic"));
    QVERIFY(status.value(QStringLiteral("bypassed")).toBool());
    QCOMPARE(status.value(QStringLiteral("micinput")).toString(),
             QStringLiteral("alsa_input.pci.usb-mic"));
}

void GuiTests::statusOfAMissingInstall()
{
    // `status` prints MISSING for both when nothing has been installed yet; the
    // window must not claim a plugin it cannot load.
    const QString text = QStringLiteral(
        "plugin:   MISSING\n"
        "binary:   MISSING\n"
        "conf:     sink=no  mic=no\n"
        "preset:   (unset)\n"
        "nodes:    \n"
        "default:  \n"
        "routed:   no\n");
    const QVariantMap status = Ctl::parseStatusText(text);
    QVERIFY(!status.value(QStringLiteral("pluginPresent")).toBool());
    QVERIFY(!status.value(QStringLiteral("binaryPresent")).toBool());
    QVERIFY(!status.value(QStringLiteral("sinkInstalled")).toBool());
    QVERIFY(!status.value(QStringLiteral("micInstalled")).toBool());
}

void GuiTests::presetListIsNameAndSummary()
{
    const QVariantList presets = Ctl::parsePresetList(QString::fromUtf8(kPresetList));

    QCOMPARE(presets.size(), 4);
    const QVariantMap first = presets.at(0).toMap();
    QCOMPARE(first.value(QStringLiteral("name")).toString(), QStringLiteral("speech"));
    QCOMPARE(first.value(QStringLiteral("summary")).toString(),
             QStringLiteral("default: spoken word, videos, lectures"));
    const QVariantMap last = presets.at(3).toMap();
    QCOMPARE(last.value(QStringLiteral("name")).toString(), QStringLiteral("noisy"));
    QCOMPARE(last.value(QStringLiteral("summary")).toString(),
             QStringLiteral("noisy room: stronger gate, more compression"));
}

void GuiTests::presetListIgnoresProse()
{
    // A blank line, a prose line with single spaces and a stray word are not
    // presets, and must not become empty rows in the window.
    const QString text = QStringLiteral(
        "speech  default: spoken word\n"
        "\n"
        "some prose without a double space\n"
        "call  aggressive: calls\n");
    const QVariantList presets = Ctl::parsePresetList(text);
    QCOMPARE(presets.size(), 2);
    QCOMPARE(presets.at(1).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("call"));
}

void GuiTests::argvPerAction()
{
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("on-sink"), QStringLiteral("call")),
             QStringList({QStringLiteral("on"), QStringLiteral("--preset"),
                          QStringLiteral("call"), QStringLiteral("--media"),
                          QStringLiteral("sink")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("on-mic"), QStringLiteral("gentle")),
             QStringList({QStringLiteral("on"), QStringLiteral("--preset"),
                          QStringLiteral("gentle"), QStringLiteral("--media"),
                          QStringLiteral("mic")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("off"), QStringLiteral("speech")),
             QStringList({QStringLiteral("off")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("preset"), QStringLiteral("noisy")),
             QStringList({QStringLiteral("preset"), QStringLiteral("noisy")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("use"), QString()),
             QStringList({QStringLiteral("use")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("unuse"), QString()),
             QStringList({QStringLiteral("unuse")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("retarget"), QString()),
             QStringList({QStringLiteral("retarget")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("input"), QStringLiteral("alsa_input.mic")),
             QStringList({QStringLiteral("input"), QStringLiteral("alsa_input.mic")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("input-mic"), QStringLiteral("alsa_input.mic")),
             QStringList({QStringLiteral("input"), QStringLiteral("alsa_input.mic"),
                          QStringLiteral("--media"), QStringLiteral("mic")}));
    QCOMPARE(Ctl::argumentsFor(QStringLiteral("output"), QStringLiteral("hw.sink")),
             QStringList({QStringLiteral("output"), QStringLiteral("hw.sink")}));
    // No action is not "the first action": an unknown word must run nothing.
    QVERIFY(Ctl::argumentsFor(QStringLiteral("nonsense"), QString()).isEmpty());
}

void GuiTests::enableOutputUsesTheSelectedPreset()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    waitForScan(ctl);
    ctl.selectPreset(QStringLiteral("noisy"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    // The preset the user picked is what `on` must carry: enabling with the
    // script's own default would silently run a different chain.
    ctl.enableOutput();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    const QStringList lines1 = recordedCalls(calls);
    QVERIFY2(lines1.contains(QStringLiteral("on --preset noisy --media sink")),
             qPrintable(lines1.join(QLatin1Char('|'))));

    // device pickers: lists arrive via the stub's sources/sinks, selecting
    // the microphone input goes through `input <raw name>`
    QTRY_VERIFY_WITH_TIMEOUT(ctl.inputLabels().size() >= 2 && ctl.outputLabels().size() >= 1, 5000);
    QCOMPARE(ctl.input(), QStringLiteral("System audio (speechfit.sink)"));
    // the stub lists one monitor source (excluded from the mic list, which
    // wants microphones) and reports a mic the host no longer lists: that
    // selection stays in the list, marked, instead of falling back to entry 0
    QCOMPARE(ctl.micLabels().size(), 2);
    QCOMPARE(ctl.micLabels().value(0), QStringLiteral("Built-in Microphone"));
    QCOMPARE(ctl.micLabels().value(1), QStringLiteral("alsa_input.stub-mic (not present)"));
    QCOMPARE(ctl.micIndex(), 1);
    // The pickers bind these indices (derived from the raw name), not a label:
    // two devices can share a description and a widget-written label binding
    // dies for good on activation.
    QCOMPARE(ctl.inputRaw(), QStringLiteral("system"));
    QCOMPARE(ctl.inputIndex(), 0);
    ctl.setInputIndex(1);
    QCOMPARE(ctl.input(), QStringLiteral("Built-in Microphone"));
    QCOMPARE(ctl.inputIndex(), 1);
    QCOMPARE(ctl.inputRaw(), QStringLiteral("alsa_input.pci.hw-mic"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    const QStringList lines = recordedCalls(calls);
    QVERIFY2(lines.contains(QStringLiteral("input alsa_input.pci.hw-mic")),
             qPrintable(lines.join(QLatin1Char('|'))));

    // A selection the host no longer lists must show as "(not present)" and
    // keep its index, not silently fall back to entry 0 (which would claim
    // "System audio" while the chain still taps the missing device).
    QFile gone(dir.filePath(QStringLiteral("state.preset.gone")));
    QVERIFY(gone.open(QIODevice::WriteOnly));
    gone.write("1");
    gone.close();
    ctl.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(ctl.inputRaw() == QLatin1String("alsa_input.gone"), 5000);
    ctl.refreshDevices();
    QTRY_VERIFY_WITH_TIMEOUT(
        ctl.inputLabels().contains(QStringLiteral("alsa_input.gone (not present)")), 5000);
    QCOMPARE(ctl.inputIndex(), ctl.inputLabels().indexOf(ctl.input()));
    QVERIFY(ctl.inputIndex() != 0);
    QCOMPARE(ctl.input(), QStringLiteral("alsa_input.gone (not present)"));
    gone.remove();
}

void GuiTests::paramsLoadOnTheFirstRead()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString ctlStub = stubCtl(dir, &calls);
    const QString binStub = stubBinary(dir);
    QVERIFY(!ctlStub.isEmpty() && !binStub.isEmpty());

    // No refresh() after this: the constructor's own read must already have the
    // parameter dump, or the pane opens empty while the preset is unchanged.
    Ctl ctl(ctlStub, binStub);
    waitForScan(ctl);

    QVERIFY(!ctl.params().isEmpty());
    QVERIFY(ctl.params().startsWith(QStringLiteral("preset          speech")));
    QVERIFY(ctl.params().contains(QStringLiteral("limiter         -1.5 dBFS ceiling")));
    QVERIFY(ctl.presets().size() >= 4);
}

void GuiTests::refreshReadsTheStatusOfAStub()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    waitForScan(ctl);

    QVERIFY(ctl.sinkInstalled());
    QVERIFY(!ctl.micInstalled());
    QVERIFY(!ctl.routed());
    QCOMPARE(ctl.preset(), QStringLiteral("speech"));
    QVERIFY(ctl.pluginPresent());
    // The binary is deliberately absent: presets must fall back, not empty the UI.
    QVERIFY(ctl.presets().size() >= 4);
    QVERIFY(!ctl.busy());

    // The device lists are fetched once at construction (sources, then sinks);
    // nothing else may have run, and in particular no command that changes the
    // session.
    const QStringList recorded = recordedCalls(calls);
    QVERIFY2(!recorded.isEmpty() && recorded.first() == QLatin1String("status"),
             qPrintable(recorded.join(QLatin1Char('|'))));
    for (const QString &line : recorded) {
        QVERIFY2(line == QLatin1String("status") || line == QLatin1String("sources")
                     || line == QLatin1String("sinks"),
                 qPrintable(QStringLiteral("unexpected call: ") + line));
    }
}

void GuiTests::mutationRunsTheStubWithoutTouchingPipeWire()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    waitForScan(ctl);
    ctl.selectPreset(QStringLiteral("call"));

    // The process runs asynchronously (a real restart takes ~2 s), so wait on the
    // app's own signal instead of sleeping.
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    QCOMPARE(ctl.preset(), QStringLiteral("call"));
    QVERIFY(ctl.lastResult().contains(QStringLiteral("done")));
    // The log is the app's only account of what happened: the command it ran, the
    // verdict, and the state it read back.
    QVERIFY(ctl.logText().contains(QStringLiteral("$ speechfit-ctl preset call")));
    QVERIFY(ctl.logText().contains(QStringLiteral("switching to preset call")));
    QVERIFY(ctl.logText().contains(QStringLiteral("state: output · preset call")));

    const QStringList lines = recordedCalls(calls);
    QVERIFY2(lines.contains(QStringLiteral("preset call")),
             qPrintable(lines.join(QLatin1Char('|'))));
    // The state is read back after the command -- that is the refresh, and the
    // reason the window shows what actually happened rather than what it asked.
    QVERIFY2(lines.last() == QStringLiteral("status"), qPrintable(lines.join(QLatin1Char('|'))));
}

void GuiTests::presetsFallBackWhenTheBinaryIsMissing()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("absent")));
    waitForScan(ctl);
    const QVariantList presets = ctl.presets();
    // Deliberately not a hard-coded count: a preset added to the table must not
    // turn a green suite red, but the order and the names still have to hold.
    QVERIFY(presets.size() >= 4);
    QCOMPARE(presets.at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("speech"));
    QCOMPARE(presets.at(1).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("call"));
    bool hasLa2a = false;
    for (const QVariant &row : presets)
        if (row.toMap().value(QStringLiteral("name")).toString() == QLatin1String("la2a"))
            hasLa2a = true;
    QVERIFY2(hasLa2a, "the LA-2A preset is missing from the fallback list");
    bool has1176 = false;
    for (const QVariant &row : presets)
        if (row.toMap().value(QStringLiteral("name")).toString() == QLatin1String("1176"))
            has1176 = true;
    QVERIFY2(has1176, "the 1176 preset is missing from the fallback list");
    bool hasCl1b = false;
    for (const QVariant &row : presets)
        if (row.toMap().value(QStringLiteral("name")).toString() == QLatin1String("cl1b"))
            hasCl1b = true;
    QVERIFY2(hasCl1b, "the CL 1B preset is missing from the fallback list");
    QVERIFY(ctl.params().isEmpty());
}

void GuiTests::meterReadsWhatThePluginPublished()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("meter"));

    writeMeterFile(path, 4, 1, -6.0, -11.2, 0.0);

    // Explicit path: the fixture stands in for the plugin's file, and the window
    // only ever reads it.
    Meter meter(path);

    QCOMPARE(meter.state(), QStringLiteral("live"));
    QVERIFY(meter.live());
    QVERIFY(qAbs(meter.inPeakDb() - (-6.0)) < 0.01);
    QVERIFY(qAbs(meter.inRmsDb() - (-9.0)) < 0.01);
    QVERIFY(qAbs(meter.outPeakDb() - (-15.0)) < 0.01);
    QVERIFY(qAbs(meter.compAvgDb() - (-11.2)) < 0.01);
    QVERIFY(qAbs(meter.compPeakDb() - (-12.5)) < 0.01);
    QVERIFY(qAbs(meter.gatePeakDb() - (-17.7)) < 0.05);
    QVERIFY(qAbs(meter.deessAvgDb() - 1.5) < 0.01);
    QVERIFY(qAbs(meter.compThresholdDb() - (-22.0)) < 0.01);
    QVERIFY(qAbs(meter.ceilingDb() - (-1.5)) < 0.01);
    QCOMPARE(meter.channels(), 2);
    QCOMPARE(meter.sampleRate(), 48000);
    // The pane reads the numbers from the plugin, not from the preset table.
    QCOMPARE(meter.path(), path);
}

void GuiTests::meterFollowsUpdatesAndStalls()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("meter"));
    writeMeterFile(path, 4, 1, -6.0, -11.2, 0.0);

    Meter meter(path);
    QVERIFY(meter.live());

    // A later publish is picked up (the file is re-read on every poll).
    writeMeterFile(path, 6, 1, -12.0, -14.0, -0.5);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(meter.inPeakDb() - (-12.0)) < 0.01, 1500);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(meter.limiterAvgDb() - (-0.5)) < 0.01, 1500);

    // Nothing publishes again: a stopped sequence is not "quiet", it is stalled,
    // and the pane has to say so instead of showing the last window for ever.
    QTRY_COMPARE_WITH_TIMEOUT(meter.state(), QStringLiteral("stalled"), 2500);
    QVERIFY(meter.live());
}

void GuiTests::meterSaysWhenThereIsNoChain()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // The plugin unloaded: it leaves the file behind with active == 0.
    const QString stopped = dir.filePath(QStringLiteral("stopped"));
    writeMeterFile(stopped, 12, 0, -6.0, -11.0, 0.0);
    Meter stoppedMeter(stopped);
    QCOMPARE(stoppedMeter.state(), QStringLiteral("stopped"));
    QVERIFY(!stoppedMeter.live());

    // No file at all: the plugin has never run in this session.
    Meter missingMeter(dir.filePath(QStringLiteral("nothing-here")));
    QCOMPARE(missingMeter.state(), QStringLiteral("off"));
    QVERIFY(!missingMeter.live());

    // A file we cannot read as a meter: say so, do not guess.
    const QString garbage = dir.filePath(QStringLiteral("garbage"));
    QFile file(garbage);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("not a meter at all");
    file.close();
    Meter garbageMeter(garbage);
    QCOMPARE(garbageMeter.state(), QStringLiteral("unknown"));
    QVERIFY(!garbageMeter.live());
}

void GuiTests::meterNamesItsFilePerChainClass()
{
    qunsetenv("SPEECHFIT_METER");
    QVERIFY(Meter::pathForMedia(QStringLiteral("sink"))
                .endsWith(QStringLiteral("/speechfit-meter-sink")));
    QVERIFY(Meter::pathForMedia(QStringLiteral("mic"))
                .endsWith(QStringLiteral("/speechfit-meter-mic")));
    // Anything that is not the mic chain is the output chain, which is what the
    // plugin does with a two-channel instance.
    QVERIFY(Meter::pathForMedia(QStringLiteral("output"))
                .endsWith(QStringLiteral("/speechfit-meter-sink")));

    // The override the plugin and the tests share.
    qputenv("SPEECHFIT_METER", "/run/user/1000/somewhere-else");
    QCOMPARE(Meter::pathForMedia(QStringLiteral("mic")),
             QStringLiteral("/run/user/1000/somewhere-else"));
    qunsetenv("SPEECHFIT_METER");
}

void GuiTests::meterLivenessWindow()
{
    const qint64 now = 100000;
    QVERIFY(Meter::isLive(2, now - 500, now));
    QVERIFY(!Meter::isLive(2, now - 700, now));
    // Never published: not live, whatever the sequence number says.
    QVERIFY(!Meter::isLive(0, 0, now));
}

void GuiTests::aSlowReadDoesNotBlockTheWindow()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    // A status that takes seconds to answer: exactly what a restarting PipeWire
    // looks like. The constructor and every refresh must return at once -- a
    // blocking read here is what made the whole window unresponsive.
    const QString calls = dir.filePath(QStringLiteral("calls.log"));
    const QString stub = writeScript(
        dir.path(), QStringLiteral("speechfit-ctl"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$1\" in\n"
                       "  status) sleep 2; "
                       "echo 'plugin:   /var/home/dan/.local/lib/ladspa/speechfit.so'; "
                       "echo 'binary:   /var/home/dan/.local/bin/speechfit'; "
                       "echo 'conf:     sink=no  mic=no'; echo 'preset:   speech'; "
                       "echo 'nodes:    '; echo 'default:  none'; echo 'routed:   no' ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\tBuilt-in Microphone\n' ;;\n"
                       "  sinks) printf 'dryrun.sink\tDry-run Sink\n' ;;\n"
                       "  *) : ;;\n"
                       "esac\n").arg(calls));
    QVERIFY(!stub.isEmpty());

    QElapsedTimer timer;
    timer.start();
    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    const qint64 constructed = timer.elapsed();
    QVERIFY2(constructed < 400, qPrintable(QStringLiteral("constructor blocked %1 ms")
                                               .arg(constructed)));
    QVERIFY(ctl.scanning());

    // A second refresh while one is in flight must not queue a third process.
    QElapsedTimer again;
    again.start();
    ctl.refresh();
    QVERIFY2(again.elapsed() < 100, "refresh blocked while a read was in flight");

    // A selection that lands while the status poll is in flight must not be
    // dropped: the poll is its own process, so only a running ctl command (the
    // busy flag) may block a picker. Gating on the poll swallowed the click
    // while the widget had already moved.
    QTRY_VERIFY_WITH_TIMEOUT(ctl.inputLabels().size() >= 2, 3000);
    QVERIFY2(ctl.scanning(), "the slow status read should still be in flight here");
    ctl.setInputIndex(1);
    QCOMPARE(ctl.inputRaw(), QStringLiteral("alsa_input.pci.hw-mic"));
    // The command runs asynchronously, so wait for the stub to have logged it.
    QTRY_VERIFY_WITH_TIMEOUT(
        recordedCalls(calls).contains(QStringLiteral("input alsa_input.pci.hw-mic")), 3000);

    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 6000);
    QVERIFY(ctl.pluginPresent());

    // A one-shot caller (--status) waits on `changed` to know the read landed, so
    // the transition has to be announced even when nothing else moved.
    QSignalSpy changed(&ctl, &Ctl::changed);
    ctl.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0 && !ctl.scanning(), 6000);
}

void GuiTests::aHungCommandIsKilledAndReported()
{
    qputenv("SPEECHFIT_CTL_TIMEOUT_MS", "400");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubHungPreset(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    waitForScan(ctl);
    ctl.selectPreset(QStringLiteral("call"));
    QVERIFY(ctl.busy());

    // Not "stuck running for ever": killed, reported, and the state re-read.
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    QVERIFY2(ctl.lastResult().contains(QStringLiteral("killed")),
             qPrintable(ctl.lastResult()));
    // The kill triggers a state re-read, so the window goes straight from "running"
    // to "reading"; wait for that read too rather than racing it.
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    qunsetenv("SPEECHFIT_CTL_TIMEOUT_MS");
}

void GuiTests::meterComparesTheChainWithItsConfig()
{
    // The config the emitter writes for `speech`, and the parameters the chain is
    // running when the indices are right.
    const QString config = QStringLiteral(
        "# speechfit - PipeWire filter chain (media=sink, preset=speech)\n"
        "context.modules = [\n"
        "    {   name = libpipewire-module-filter-chain\n"
        "        args = {\n"
        "            filter.graph = {\n"
        "                nodes = [ { type = ladspa name = sf label = speechfit_stereo\n"
        "                    control = {\n"
        "                        0 = 85.00\n"
        "                        1 = -2.00\n"
        "                        2 = 2800\n"
        "                        3 = 3.50\n"
        "                        7 = -22.0\n"
        "                        16 = -1.5\n"
        "                    } }\n"
        "                ]\n"
        "                audio.channels   = 2\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "]\n");

    SfMeter meter{};
    meter.magic = SF_METER_MAGIC;
    meter.active = 1;
    meter.applied[0] = 85.0f;
    meter.applied[1] = -2.0f;
    meter.applied[2] = 2800.0f;
    meter.applied[3] = 3.5f;
    meter.applied[7] = -22.0f;
    meter.applied[16] = -1.5f;
    QCOMPARE(Meter::compareConfig(config, meter), QString());

    // The signature of the index bug this check exists for: the config asks for
    // one value and the chain is running another (the fourth value landing on the
    // fifth control, and so on).
    SfMeter shifted = meter;
    shifted.applied[0] = 0.0f;   // untouched: the config never reached it
    shifted.applied[4] = 85.0f;  // ...because 85 went to clarity instead
    const QString verdict = Meter::compareConfig(config, shifted);
    QVERIFY(!verdict.isEmpty());
    QVERIFY2(verdict.contains(QStringLiteral("control 0")), qPrintable(verdict));
    QVERIFY(verdict.contains(QStringLiteral("85")));

    // Nothing to compare against is said, not silently reported as a match.
    const QString noControls = Meter::compareConfig(
        QStringLiteral("context.modules = [ { name = libpipewire-module-adapter } ]\n"), meter);
    QVERIFY(!noControls.isEmpty());
}

void GuiTests::meterWaitsForAChainBeforeJudgingItsConfig()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString conf = dir.filePath(QStringLiteral("90-speechfit-sink.conf"));
    const QString meterFile = dir.filePath(QStringLiteral("speechfit-meter-sink"));

    QFile config(conf);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("context.modules = [ { args = { filter.graph = {\n"
                 "  nodes = [ { control = { 0 = 85.00 } } ]\n"
                 "} } } ]\n");
    config.close();

    // The plugin publishes only what it was given; a file with the right magic and
    // these values stands in for a chain that is running the config.
    const auto publish = [](const QString &path, double highpass) {
        SfMeter published{};
        published.magic = SF_METER_MAGIC;
        published.seq = 8;  // even: a stable publish (7 would be mid-write)
        published.active = 1;
        published.ch = 2;
        published.fs = 48000;
        published.applied[0] = static_cast<float>(highpass);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        const qint64 written = file.write(reinterpret_cast<const char *>(&published),
                                          sizeof(published));
        file.close();
        return written == static_cast<qint64>(sizeof(published));
    };

    qputenv("SPEECHFIT_CONFIG", conf.toUtf8());
    qputenv("SPEECHFIT_METER", meterFile.toUtf8());

    Meter meter;
    QCOMPARE(meter.configPath(), conf);
    QVERIFY(meter.configPresent());
    // No chain has published anything: the config cannot be judged yet, and
    // "mismatch" here would be a lie (this used to be reported as one).
    QVERIFY(!meter.configCompared());
    QVERIFY(!meter.configMatches());

    QVERIFY(publish(meterFile, 85.0));
    QTRY_VERIFY_WITH_TIMEOUT(meter.configCompared(), 5000);
    QVERIFY(meter.configMatches());
    QVERIFY(meter.configDetail().isEmpty());

    // A chain running a different value than the config asks for, which is the
    // whole point of the check.
    QVERIFY(publish(meterFile, 110.0));
    QTRY_VERIFY_WITH_TIMEOUT(meter.configCompared() && !meter.configMatches(), 5000);
    QVERIFY2(meter.configDetail().contains(QStringLiteral("control 0")),
             qPrintable(meter.configDetail()));

    qunsetenv("SPEECHFIT_CONFIG");
    qunsetenv("SPEECHFIT_METER");
}

void GuiTests::userValuesAreParsedFromKeyValueLines()
{
    const QVariantMap values = Ctl::parseUserValues(QStringLiteral(
        "# a comment\n"
        "hpf = 132\n"
        "threshold = -31.0\n"
        "ratio=4.50\n"
        "\n"
        "garbage without equals\n"
        "empty = \n"));
    QCOMPARE(values.size(), 3);
    QCOMPARE(values.value(QStringLiteral("hpf")).toString(), QStringLiteral("132"));
    QCOMPARE(values.value(QStringLiteral("threshold")).toString(), QStringLiteral("-31.0"));
    QCOMPARE(values.value(QStringLiteral("ratio")).toString(), QStringLiteral("4.50"));

    // Every key the editor knows has a flag of its own: a key without a flag
    // would silently save as the default.
    const QStringList arguments = Ctl::savePresetArguments(QStringLiteral("la2a"), values);
    QCOMPARE(arguments.first(), QStringLiteral("--preset"));
    QCOMPARE(arguments.at(1), QStringLiteral("la2a"));
    QCOMPARE(arguments.last(), QStringLiteral("--save-preset"));
    const QString joined = arguments.join(QLatin1Char(' '));
    QVERIFY2(joined.contains(QStringLiteral("--hpf 132")), qPrintable(joined));
    QVERIFY2(joined.contains(QStringLiteral("--threshold -31.0")), qPrintable(joined));
    QVERIFY2(joined.contains(QStringLiteral("--ratio 4.50")), qPrintable(joined));

    // Keys that are not values of the schema are left out rather than passed as
    // a flag the CLI would reject.
    QVERIFY(!Ctl::savePresetArguments(QStringLiteral("user"),
                                      {{QStringLiteral("bogus"), QStringLiteral("1")}})
                 .join(QLatin1Char(' ')).contains(QStringLiteral("bogus")));
}

void GuiTests::saveUserPresetSendsEveryFlagAndAppliesItWhenCurrent()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString ctlStub = stubCtl(dir, &ctlCalls);
    const QString binCalls = dir.filePath(QStringLiteral("bin-calls.log"));
    const QString binStub = writeScript(dir.path(), QStringLiteral("userbin"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$*\" in\n"
                       "  --get-user) echo 'hpf = 132'; echo 'threshold = -31.0' "
                       ";;\n"
                       "  *--save-preset*) echo \"saved preset $2 to /tmp/preset\" ;;\n"
                       "  *--reset-preset*) echo \"reset preset $2 to built-in values\" ;;\n"
                       "esac\n").arg(binCalls));
    QVERIFY(!ctlStub.isEmpty() && !binStub.isEmpty());

    Ctl ctl(ctlStub, binStub);
    waitForScan(ctl);

    const QVariantMap values = ctl.userValues();
    QCOMPARE(values.value(QStringLiteral("hpf")).toString(), QStringLiteral("132"));
    QCOMPARE(values.value(QStringLiteral("threshold")).toString(), QStringLiteral("-31.0"));

    // Make `user` the live preset: saving must then rewrite the chain config so
    // the edit is audible, not just stored.
    ctl.selectPreset(QStringLiteral("user"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    QVariantMap edited;
    edited.insert(QStringLiteral("hpf"), QStringLiteral("150"));
    edited.insert(QStringLiteral("threshold"), QStringLiteral("-26.5"));
    edited.insert(QStringLiteral("ratio"), QStringLiteral("4.5"));
    QVERIFY(ctl.savePreset(QStringLiteral("user"), edited));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    const QStringList binLines = recordedCalls(binCalls);
    QVERIFY2(binLines.contains(QStringLiteral("--preset user --hpf 150 --threshold -26.5 "
                                              "--ratio 4.5 --save-preset")),
             qPrintable(binLines.join(QLatin1Char('|'))));
    const QStringList ctlLines = recordedCalls(ctlCalls);
    // Once from selectPreset, once more because saving re-applied the live preset.
    int presets = 0;
    for (const QString &line : ctlLines)
        if (line == QLatin1String("preset user"))
            presets++;
    QVERIFY2(presets >= 2, qPrintable(ctlLines.join(QLatin1Char('|'))));
    // The apply that follows a save reports its own completion as lastResult, so
    // the save's verdict is read where every command's is: the log.
    QVERIFY2(ctl.logText().contains(QStringLiteral("preset user saved")),
             qPrintable(ctl.logText()));
}

void GuiTests::saveUserPresetReportsTheCliError()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString ctlStub = stubCtl(dir, &ctlCalls);
    const QString binStub = writeScript(dir.path(), QStringLiteral("userbin"),
        QStringLiteral("#!/bin/sh\n"
                       "case \"$*\" in\n"
                       "  --get-user) echo 'hpf = 85' ;;\n"
                       "  *--save-preset*) echo 'speechfit: Comp ratio (ratio) must be "
                       "between 1 and 20 :1' >&2; exit 2 ;;\n"
                       "esac\n"));
    QVERIFY(!ctlStub.isEmpty() && !binStub.isEmpty());

    Ctl ctl(ctlStub, binStub);
    waitForScan(ctl);
    QVERIFY(!ctl.savePreset(QStringLiteral("user"),
                            {{QStringLiteral("ratio"), QStringLiteral("99")}}));
    QVERIFY2(ctl.lastResult().contains(QStringLiteral("failed")), qPrintable(ctl.lastResult()));
    QVERIFY2(ctl.lastResult().contains(QStringLiteral("ratio")), qPrintable(ctl.lastResult()));
    // Nothing was applied: the chain was not told to switch presets.
    for (const QString &line : recordedCalls(ctlCalls))
        QVERIFY2(!line.startsWith(QLatin1String("preset ")), qPrintable(line));
}

void GuiTests::builtInPresetSavesAndResetsThroughItsOverride()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString ctlStub = stubCtl(dir, &ctlCalls);
    const QString binCalls = dir.filePath(QStringLiteral("bin-calls.log"));
    const QString binStub = writeScript(dir.path(), QStringLiteral("userbin"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$*\" in\n"
                       "  *--save-preset*) echo \"saved preset $2\" ;;\n"
                       "  *--reset-preset*) echo \"reset preset $2 to built-in values\" ;;\n"
                       "esac\n").arg(binCalls));
    QVERIFY(!ctlStub.isEmpty() && !binStub.isEmpty());

    Ctl ctl(ctlStub, binStub);
    waitForScan(ctl);
    ctl.selectPreset(QStringLiteral("la2a"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    QVERIFY(ctl.savePreset(QStringLiteral("la2a"),
                           {{QStringLiteral("hpf"), QStringLiteral("155")}}));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    QVERIFY(ctl.resetPreset(QStringLiteral("la2a")));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    const QStringList binLines = recordedCalls(binCalls);
    QVERIFY2(binLines.contains(QStringLiteral("--preset la2a --hpf 155 --save-preset")),
             qPrintable(binLines.join(QLatin1Char('|'))));
    QVERIFY2(binLines.contains(QStringLiteral("--preset la2a --reset-preset")),
             qPrintable(binLines.join(QLatin1Char('|'))));
    // Both saved and reset applied to the live preset: two switches plus the first.
    int switches = 0;
    for (const QString &line : recordedCalls(ctlCalls))
        if (line == QLatin1String("preset la2a"))
            switches++;
    QVERIFY2(switches >= 3, qPrintable(recordedCalls(ctlCalls).join(QLatin1Char('|'))));
    QVERIFY(ctl.logText().contains(QStringLiteral("preset la2a saved")));
    QVERIFY(ctl.logText().contains(QStringLiteral("preset la2a reset")));
}

void GuiTests::theRealCtlScriptAcceptsWhatTheWindowSends()
{
    // Every other test here injects a stub script, and a stub accepts anything --
    // which is exactly how a preset click stayed broken in the real window for
    // real: the window sends `preset NAME` and the script rejected a bare name as
    // an unknown option, so the click changed nothing. This test runs the *real*
    // script, in its dry run (config and state files for real, nothing about the
    // session touched), against a throwaway HOME.
    const QString root = repoRoot();
    if (root.isEmpty())
        QSKIP("no repository next to the test binary");

    QTemporaryDir home;
    QVERIFY(home.isValid());
    const QString binDir = home.filePath(QStringLiteral("home/.local/bin"));
    const QString plugDir = home.filePath(QStringLiteral("home/.local/lib/ladspa"));
    QVERIFY(QDir().mkpath(binDir));
    QVERIFY(QDir().mkpath(plugDir));
    QVERIFY(QFile::copy(root + QStringLiteral("/speechfit"),
                        binDir + QStringLiteral("/speechfit")));
    QVERIFY(QFile::copy(root + QStringLiteral("/speechfit.so"),
                        plugDir + QStringLiteral("/speechfit.so")));
    const QString bin = binDir + QStringLiteral("/speechfit");
    QVERIFY(QFile::setPermissions(bin, QFile::permissions(bin) | QFile::ExeOwner));

    qputenv("HOME", home.filePath(QStringLiteral("home")).toUtf8());
    qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
    qputenv("XDG_STATE_HOME", home.filePath(QStringLiteral("state")).toUtf8());
    qputenv("SPEECHFIT_CTL_DRYRUN", "1");
    qputenv("SPEECHFIT_CTL_TARGET", "dryrun.sink");

    const QString conf = home.filePath(
        QStringLiteral("config/pipewire/pipewire.conf.d/90-speechfit-sink.conf"));
    Ctl ctl(root + QStringLiteral("/bin/speechfit-ctl"), bin);
    waitForScan(ctl);

    ctl.enableOutput();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 15000);
    QVERIFY2(QFile::exists(conf), qPrintable(ctl.lastResult()));
    const auto valueOf = [](const QString &text, const QString &index) {
        for (const QString &line : text.split(QLatin1Char('\n'))) {
            const QString trimmed = line.trimmed();
            if (trimmed.startsWith(index + QStringLiteral(" = ")))
                return trimmed.mid(index.size() + 3).toDouble();
        }
        return 0.0;
    };
    QString text = readAll(conf);
    QVERIFY(qAbs(valueOf(text, QStringLiteral("0")) - 85.0) < 0.01);  // speech

    // The click the window makes, against the script the window actually runs.
    ctl.selectPreset(QStringLiteral("call"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 15000);
    QVERIFY2(!ctl.logText().contains(QStringLiteral("unknown option")), qPrintable(ctl.logText()));
    text = readAll(conf);
    QVERIFY2(qAbs(valueOf(text, QStringLiteral("0")) - 110.0) < 0.01,
             qPrintable(ctl.logText()));
    QCOMPARE(readAll(home.filePath(QStringLiteral("state/speechfit/preset"))).trimmed(),
             QStringLiteral("call"));

    // ...and the window agrees with what the script stored.
    ctl.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 15000);
    QCOMPARE(ctl.preset(), QStringLiteral("call"));

    ctl.disableAll();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 15000);
    QVERIFY(!QFile::exists(conf));
}


void GuiTests::initTestCase()
{
    // Keep every test out of the real rack: no rack binary unless a test opts in.
    qputenv("SPEECHFIT_RACK_BIN", "/nonexistent/hururack");
    qputenv("SPEECHFIT_RACK_CTL", "/nonexistent/hururack-ctl");
}

void GuiTests::cleanupTestCase()
{
    qunsetenv("SPEECHFIT_RACK_BIN");
    qunsetenv("SPEECHFIT_RACK_CTL");
}

void GuiTests::rackModeDrivesTheRackSlot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString ctlStub = stubCtl(dir, nullptr);
    const QString binStub = stubBinary(dir);
    QVERIFY(!ctlStub.isEmpty() && !binStub.isEmpty());

    // A rack binary that claims speechfit_stereo is slot 2 and logs every set.
    const QString rackCalls = dir.filePath(QStringLiteral("rack-calls.log"));
    const QString rackBin = writeScript(dir.path(), QStringLiteral("hururack"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$1\" in\n"
                       "  --slot-of) echo 2; exit 0 ;;\n"
                       "  set) echo \"slot 2 set ok\"; exit 0 ;;\n"
                       "esac\n"
                       "exit 0\n").arg(rackCalls));
    QVERIFY(!rackBin.isEmpty());

    const QString rackCtlCalls = dir.filePath(QStringLiteral("rackctl-calls.log"));
    const QString rackCtl = writeScript(dir.path(), QStringLiteral("hururack-ctl"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo 'binary:   /tmp/hururack'\n"
                       "    echo 'conf:     /tmp/config/pipewire/pipewire.conf.d/90-hururack-sink.conf'\n"
                       "    echo 'target:   hw.sink'\n"
                       "    echo 'slots:    0 hurusat_sat 1 flexeq_eq 2 speechfit_stereo'\n"
                       "    echo 'others:   '\n"
                       "    echo 'nodes:    rack.sink'\n"
                       "    echo 'default:  rack.sink'\n"
                       "    echo 'routed:   yes'\n"
                       "    ;;\n"
                       "  *) echo \"hururack-ctl $1\" ;;\n"
                       "esac\n").arg(rackCtlCalls));
    QVERIFY(!rackCtl.isEmpty());

    const QByteArray oldRackBin = qgetenv("SPEECHFIT_RACK_BIN");
    const QByteArray oldRackCtl = qgetenv("SPEECHFIT_RACK_CTL");
    const QByteArray oldState = qgetenv("XDG_STATE_HOME");
    const QByteArray oldConfig = qgetenv("XDG_CONFIG_HOME");
    qputenv("SPEECHFIT_RACK_BIN", rackBin.toUtf8());
    qputenv("SPEECHFIT_RACK_CTL", rackCtl.toUtf8());
    qputenv("XDG_STATE_HOME", (dir.path() + "/state").toUtf8());
    qputenv("XDG_CONFIG_HOME", (dir.path() + "/config").toUtf8());

    Ctl ctl(ctlStub, binStub);
    waitForScan(ctl);
    QVERIFY2(ctl.racked(), "Ctl did not detect the speechfit slot in the rack");
    QCOMPARE(ctl.rackSlot(), 2);
    QVERIFY(ctl.sinkInstalled());
    QVERIFY(ctl.routed());
    QCOMPARE(ctl.nodes(), QStringLiteral("rack.sink"));

    // Preset switch: all 18 effect controls written to rack slot 2 in port
    // order, Bypass (control 18) forced to 0, then applied LIVE through the
    // plugin's shared parameter file -- never a rack reload (a PipeWire restart
    // drops every playing stream) and never `speechfit-ctl preset` (that would
    // rewrite the standalone config and fight the rack).
    ctl.selectPreset(QStringLiteral("noisy"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    waitForScan(ctl);
    const QStringList rackLines = readAll(rackCalls).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    QString setLine;
    for (const QString &line : rackLines)
        if (line.startsWith(QStringLiteral("set "))) setLine = line;
    QVERIFY2(setLine.startsWith(QStringLiteral("set 2 0 85 1 -2.0 2 2800 ")),
             qPrintable(setLine));
    QVERIFY2(setLine.contains(QStringLiteral("17 -1.5")), qPrintable(setLine));
    QVERIFY2(setLine.endsWith(QStringLiteral("18 0")), qPrintable(setLine));
    QVERIFY2(readAll(dir.filePath(QStringLiteral("cli-calls.log"))).contains(QStringLiteral("--live")),
             "a rack preset change must publish to the live parameter file");
    QVERIFY2(!readAll(rackCtlCalls).contains(QStringLiteral("reload")),
             "a preset change must not reload/restart the rack");
    QVERIFY2(!readAll(dir.filePath(QStringLiteral("calls.log"))).contains(QStringLiteral("preset noisy")),
             "speechfit-ctl preset must not run in rack mode");

    // Chain actions go to the rack, not to speechfit-ctl's own sink chain.
    ctl.enableOutput();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    waitForScan(ctl);
    QVERIFY2(readAll(rackCtlCalls).contains(QStringLiteral("on")), readAll(rackCtlCalls).toUtf8());
    ctl.disableAll();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    waitForScan(ctl);
    QVERIFY(readAll(rackCtlCalls).contains(QStringLiteral("off")));
    ctl.routeToHardware();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    waitForScan(ctl);
    QVERIFY(readAll(rackCtlCalls).contains(QStringLiteral("unuse")));
    QVERIFY2(!readAll(dir.filePath(QStringLiteral("calls.log"))).contains(QStringLiteral("on ")),
             "speechfit-ctl on/off must not run in rack mode");

    // The selected preset is remembered for the next launch.
    QVERIFY2(readAll(dir.filePath(QStringLiteral("state/speechfit/rack-preset"))).contains(QStringLiteral("noisy")),
             "rack preset name was not remembered");

    qputenv("SPEECHFIT_RACK_BIN", oldRackBin);
    qputenv("SPEECHFIT_RACK_CTL", oldRackCtl);
    if (oldState.isEmpty()) qunsetenv("XDG_STATE_HOME"); else qputenv("XDG_STATE_HOME", oldState);
    if (oldConfig.isEmpty()) qunsetenv("XDG_CONFIG_HOME"); else qputenv("XDG_CONFIG_HOME", oldConfig);
}

QTEST_GUILESS_MAIN(GuiTests)

#include "gui_tests.moc"
