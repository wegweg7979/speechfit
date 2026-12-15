// The window's decisions live in Ctl, and every one of them is fed text that a
// real `speechfit-ctl status` printed, or arithmetic on that text. These tests
// hold both halves: the parsers against captured output, and the command path
// against a stub script -- so nothing here can restart the user's PipeWire.

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "ctl.h"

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
    const QString body =
        QStringLiteral("#!/bin/sh\n"
                       "case \"$*\" in\n"
                       "  --list) cat <<'EOF'\n%1EOF\n    ;;\n"
                       "  *--params*) cat <<'EOF'\n%2EOF\n    ;;\n"
                       "esac\n")
            .arg(QString::fromUtf8(kPresetList), QString::fromUtf8(kParamsSpeech));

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
                       "    echo 'nodes:    '\n"
                       "    echo 'default:  alsa_output.usb-Focusrite_Scarlett_2i2_USB_Y89U725253DB21-00.analog-stereo'\n"
                       "    echo 'routed:   no'\n"
                       "    ;;\n"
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

}  // namespace

class GuiTests : public QObject
{
    Q_OBJECT

private slots:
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
    ctl.selectPreset(QStringLiteral("noisy"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    // The preset the user picked is what `on` must carry: enabling with the
    // script's own default would silently run a different chain.
    ctl.enableOutput();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);

    const QStringList lines = recordedCalls(calls);
    QVERIFY2(lines.contains(QStringLiteral("on --preset noisy --media sink")),
             qPrintable(lines.join(QLatin1Char('|'))));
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

    QVERIFY(!ctl.params().isEmpty());
    QVERIFY(ctl.params().startsWith(QStringLiteral("preset          speech")));
    QVERIFY(ctl.params().contains(QStringLiteral("limiter         -1.5 dBFS ceiling")));
    QCOMPARE(ctl.presets().size(), 4);
}

void GuiTests::refreshReadsTheStatusOfAStub()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));

    QVERIFY(ctl.sinkInstalled());
    QVERIFY(!ctl.micInstalled());
    QVERIFY(!ctl.routed());
    QCOMPARE(ctl.preset(), QStringLiteral("speech"));
    QVERIFY(ctl.pluginPresent());
    // The binary is deliberately absent: presets must fall back, not empty the UI.
    QCOMPARE(ctl.presets().size(), 4);
    QVERIFY(!ctl.busy());

    QCOMPARE(recordedCalls(calls).join(QLatin1Char('|')), QStringLiteral("status"));
}

void GuiTests::mutationRunsTheStubWithoutTouchingPipeWire()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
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
    const QVariantList presets = ctl.presets();
    QCOMPARE(presets.size(), 4);
    QCOMPARE(presets.at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("speech"));
    QCOMPARE(presets.at(1).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("call"));
    QVERIFY(ctl.params().isEmpty());
}

QTEST_GUILESS_MAIN(GuiTests)

#include "gui_tests.moc"
