// Clicks the real window.
//
// The unit tests cover what Ctl does with arguments; they cannot see whether a
// click on a preset row reaches it at all. That is a different failure -- the row
// renders, the app looks fine, and nothing happens -- and it is invisible to every
// test in gui_tests.cpp. This loads src/gui/Main.qml exactly as main.cpp does,
// with the same root context properties, and sends a real mouse click through the
// window's input path.
//
// Offscreen, with a stub speechfit-ctl, so no test can restart the user's
// PipeWire. Run with QT_QPA_PLATFORM=offscreen (ctest sets it).

#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>

#include "ctl.h"
#include "meter.h"
#include "theme.h"

namespace {

// Records every call and keeps the preset in a state file, like the real script.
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
                       "    echo 'conf:     sink=no  mic=no'\n"
                       "    echo \"preset:   $preset\"\n"
                       "    echo 'nodes:    '\n"
                       "    echo 'default:  none'\n"
                       "    echo 'routed:   no'\n"
                       "    ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\tBuilt-in Microphone\n' ;;\n"
                       "  sinks) printf 'alsa_output.pci.hw-speakers\tBuilt-in Speakers\n' ;;\n"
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

// Every PresetRow in the window: the compiled QML gives the delegates names like
// `PresetRow_QMLTYPE_12`, so match on the properties the component declares.
// (Signals are not properties, so `picked` cannot be part of the test.)
void collectPresetRows(QQuickItem *item, QList<QQuickItem *> *rows)
{
    if (item->property("name").isValid() && item->property("summary").isValid()
        && item->property("current").isValid())
        rows->append(item);
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children)
        collectPresetRows(child, rows);
}

// Items the editor is made of, found by the properties they declare: the
// editor itself owns `fieldModel`, a button owns `label` and `primary`.
void collectByProperties(QQuickItem *item, QList<QQuickItem *> *out,
                         const QStringList &properties)
{
    bool match = true;
    for (const QString &property : properties)
        if (!item->property(property.toUtf8().constData()).isValid())
            match = false;
    if (match)
        out->append(item);
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children)
        collectByProperties(child, out, properties);
}

// Printed when nothing was found: a wiring test that cannot see the thing it
// clicks has to say what it did see. Only the app's own components, which is
// what a wiring failure is ever about.
void dumpTree(QQuickItem *item, int depth)
{
    if (depth > 8)
        return;
    const QString className = QLatin1String(item->metaObject()->className());
    if (className.contains(QLatin1String("QMLTYPE")) || className.contains(QLatin1String("Layout")))
        qInfo("%*s%s", depth * 2, "", qPrintable(className));
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children)
        dumpTree(child, depth + 1);
}

}  // namespace

class QmlWiringTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void clickingAPresetRunsIt();
    void clickingThePresetAlreadyOnDoesNothing();
    void userEditorLoadsAndSavesThroughTheCli();
    void userEditorControlsAreKnobsSlidersAndSwitches();
    void presetSelectionLoadsItsValuesAndGreysUnsupportedStages();
    void rackedLocksRoutingPickers();
};

void QmlWiringTests::initTestCase()
{
    // Keep the window tests off the user's live rack: real ~/.local/bin/hururack
    // exists and may have a speechfit slot, which would route preset picks away
    // from the stub speechfit-ctl these tests assert on.
    qputenv("SPEECHFIT_RACK_BIN", "/nonexistent/hururack");
    qputenv("SPEECHFIT_RACK_CTL", "/nonexistent/hururack-ctl");
}

void QmlWiringTests::cleanupTestCase()
{
    qunsetenv("SPEECHFIT_RACK_BIN");
    qunsetenv("SPEECHFIT_RACK_CTL");
}

void QmlWiringTests::clickingAPresetRunsIt()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), true);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));

    if (engine.rootObjects().isEmpty())
        QFAIL("the window failed to load (see the warnings above)");

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    // The presets live in a dropdown now: click its box to open the list.
    QList<QQuickItem *> selectors;
    collectByProperties(window->contentItem(), &selectors, {QStringLiteral("presetSelector")});
    QCOMPARE(selectors.size(), 1);
    QQuickItem *selector = selectors.first();
    const QPointF boxCentre = selector->mapToScene(
        QPointF(selector->width() / 2, selector->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, boxCentre.toPoint());
    QTest::qWait(150);

    QList<QQuickItem *> rows;
    collectPresetRows(window->contentItem(), &rows);
    // One row per preset the app was given -- a preset added to the table must not
    // make this red, but a row that goes missing must.
    if (rows.size() != ctl.presets().size())
        dumpTree(window->contentItem(), 0);
    QCOMPARE(rows.size(), ctl.presets().size());
    QVERIFY(rows.size() >= 4);

    // Whichever row is not the current preset: that is the click the user makes.
    QQuickItem *target = nullptr;
    for (QQuickItem *row : rows) {
        if (row->property("name").toString() == QLatin1String("call"))
            target = row;
    }
    QVERIFY2(target, "no row named 'call'");
    const int callsBefore = recordedCalls(calls).size();

    const QPointF centre = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
    QTest::qWait(50);

    const QStringList callsAfter = recordedCalls(calls);
    QVERIFY2(callsAfter.contains(QStringLiteral("preset call")),
             qPrintable(QStringLiteral("click produced: ") + callsAfter.join(QLatin1Char('|'))));
    QVERIFY(callsAfter.size() > callsBefore);
}

void QmlWiringTests::clickingThePresetAlreadyOnDoesNothing()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), false);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    QList<QQuickItem *> selectors;
    collectByProperties(window->contentItem(), &selectors, {QStringLiteral("presetSelector")});
    QCOMPARE(selectors.size(), 1);
    QQuickItem *selector = selectors.first();
    const QPointF boxCentre = selector->mapToScene(
        QPointF(selector->width() / 2, selector->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, boxCentre.toPoint());
    QTest::qWait(150);

    QList<QQuickItem *> rows;
    collectPresetRows(window->contentItem(), &rows);
    QCOMPARE(rows.size(), ctl.presets().size());

    QQuickItem *current = nullptr;
    for (QQuickItem *row : rows) {
        if (row->property("name").toString() == ctl.preset())
            current = row;
    }
    QVERIFY2(current, "no row matching the preset the chain reports");

    const QPointF centre = current->mapToScene(QPointF(current->width() / 2, current->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
    QTest::qWait(50);

    // Re-selecting what is already live would restart the chain for nothing: a
    // 2 s dropout on every stray click.
    const QStringList callsAfter = recordedCalls(calls);
    for (const QString &line : callsAfter)
        QVERIFY2(!line.startsWith(QLatin1String("preset ")),
                 qPrintable(QStringLiteral("re-selecting ran: ") + line));
}

void QmlWiringTests::userEditorLoadsAndSavesThroughTheCli()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString stub = stubCtl(dir, &ctlCalls);
    QVERIFY(!stub.isEmpty());
    const QString binCalls = dir.filePath(QStringLiteral("bin-calls.log"));
    const QString binStub = dir.filePath(QStringLiteral("speechfit"));
    {
        QFile file(binStub);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(QStringLiteral("#!/bin/sh\n"
                                  "printf '%s\\n' \"$*\" >> %1\n"
                                  "case \"$*\" in\n"
                                  "  --get-user) echo 'hpf = 132'; echo 'ratio = 4.50' ;;\n"
                                  "  *--save-preset*) echo \"saved preset $2\" ;;\n"
                                  "esac\n").arg(binCalls).toUtf8());
        file.close();
        file.setPermissions(file.permissions() | QFile::ExeOwner);
    }

    Ctl ctl(stub, binStub);
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    // The panel is read-only on built-in presets: switch to `user` first.
    ctl.selectPreset(QStringLiteral("user"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), false);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));
    if (engine.rootObjects().isEmpty())
        QFAIL("the window failed to load (see the warnings above)");

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    QList<QQuickItem *> editors;
    collectByProperties(window->contentItem(), &editors, {QStringLiteral("fieldModel")});
    QCOMPARE(editors.size(), 1);
    QQuickItem *editor = editors.first();
    QVERIFY2(QMetaObject::invokeMethod(editor, "load"), "editor.load() could not be called");
    window->setProperty("showUserEditor", true);
    QTest::qWait(100);

    const QVariantMap values = editor->property("values").toMap();
    QCOMPARE(values.value(QStringLiteral("hpf")).toString(), QStringLiteral("132"));
    QCOMPARE(values.value(QStringLiteral("ratio")).toString(), QStringLiteral("4.50"));
    // A key the CLI did not print keeps its fallback, so the editor never saves
    // an empty field.
    QVERIFY(values.contains(QStringLiteral("ceiling")));

    QList<QQuickItem *> buttons;
    collectByProperties(window->contentItem(), &buttons,
                        {QStringLiteral("label"), QStringLiteral("primary")});
    QQuickItem *saveAndUse = nullptr;
    for (QQuickItem *button : buttons)
        if (button->property("label").toString() == QLatin1String("save"))
            saveAndUse = button;
    QVERIFY2(saveAndUse, "no save button in the editor");

    const QPointF centre = saveAndUse->mapToScene(
        QPointF(saveAndUse->width() / 2, saveAndUse->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
    QTest::qWait(200);

    const QStringList binLines = recordedCalls(binCalls);
    QString saveLine;
    for (const QString &line : binLines)
        if (line.endsWith(QLatin1String("--save-preset")))
            saveLine = line;
    QVERIFY2(!saveLine.isEmpty(), qPrintable(binLines.join(QLatin1Char('|'))));
    QVERIFY2(saveLine.startsWith(QStringLiteral("--preset user ")), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--hpf 132")), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--ratio 4.50")), qPrintable(saveLine));
    const QStringList ctlLines = recordedCalls(ctlCalls);
    QVERIFY2(ctlLines.contains(QStringLiteral("preset user")),
             qPrintable(ctlLines.join(QLatin1Char('|'))));
}

// Finds one item in the window by its QML objectName.
QQuickItem *findByName(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    const QList<QQuickItem *> children = item->childItems();
    for (QQuickItem *child : children) {
        if (QQuickItem *found = findByName(child, name))
            return found;
    }
    return nullptr;
}

void QmlWiringTests::userEditorControlsAreKnobsSlidersAndSwitches()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString stub = stubCtl(dir, &ctlCalls);
    QVERIFY(!stub.isEmpty());
    const QString binCalls = dir.filePath(QStringLiteral("bin-calls.log"));
    const QString binStub = dir.filePath(QStringLiteral("speechfit"));
    {
        QFile file(binStub);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(QStringLiteral("#!/bin/sh\n"
                                  "printf '%s\\n' \"$*\" >> %1\n"
                                  "case \"$*\" in\n"
                                  "  --get-user) echo 'hpf = 85'; echo 'deess = 5.0'; "
                                  "echo 'threshold = -22.0'; echo 'ratio = 4.50' ;;\n"
                                  "  *--save-preset*) echo \"saved preset $2\" ;;\n"
                                  "esac\n").arg(binCalls).toUtf8());
        file.close();
        file.setPermissions(file.permissions() | QFile::ExeOwner);
    }

    Ctl ctl(stub, binStub);
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    // The panel is read-only on built-in presets: switch to `user` first.
    ctl.selectPreset(QStringLiteral("user"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), false);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));
    if (engine.rootObjects().isEmpty())
        QFAIL("the window failed to load (see the warnings above)");

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    QList<QQuickItem *> editors;
    collectByProperties(window->contentItem(), &editors, {QStringLiteral("fieldModel")});
    QCOMPARE(editors.size(), 1);
    QQuickItem *editor = editors.first();
    QVERIFY(QMetaObject::invokeMethod(editor, "load"));
    QTest::qWait(100);

    // Knobs, sliders and a switch, not just a grid of text fields.
    QQuickItem *hpfKnob = findByName(window->contentItem(), QStringLiteral("knob-hpf"));
    QQuickItem *thresholdSlider = findByName(window->contentItem(), QStringLiteral("slider-threshold"));
    QQuickItem *deessSwitch = findByName(window->contentItem(), QStringLiteral("switch-deess"));
    QVERIFY2(hpfKnob && hpfKnob->property("sweep").isValid(), "no knob for high-pass");
    QVERIFY2(thresholdSlider && thresholdSlider->property("fraction").isValid(),
             "no slider for comp threshold");
    QVERIFY2(deessSwitch && deessSwitch->property("checked").isValid(),
             "no switch for the de-esser");
    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QVERIFY2(inPicker && outPicker, "device pickers not found");
    QQuickItem *micPicker = findByName(window->contentItem(), QStringLiteral("micPicker"));
    QVERIFY2(micPicker, "mic picker not found");
    QVERIFY2(findByName(window->contentItem(), QStringLiteral("devicesRefresh")),
             "devicesRefresh not found");

    // The pickers follow the model through a Binding object on the index
    // property (the stub ctl answers sources/sinks, so both lists are filled).
    QTRY_COMPARE(inPicker->property("count").toInt(), ctl.inputLabels().size());
    QTRY_COMPARE(outPicker->property("count").toInt(), ctl.outputLabels().size());
    QVERIFY2(inPicker->property("count").toInt() >= 2, "the input picker is empty");
    QCOMPARE(inPicker->property("currentIndex").toInt(), ctl.inputIndex());
    QCOMPARE(outPicker->property("currentIndex").toInt(), ctl.outputIndex());
    QCOMPARE(micPicker->property("currentIndex").toInt(), ctl.micIndex());
    // Falsify the binding claim: a ComboBox writes currentIndex itself on
    // activation, and that write is a JS assignment, which kills a plain
    // `currentIndex:` binding for good. A Binding object survives it, so the
    // next changed() re-syncs the picker to the model instead of leaving it
    // stuck on the item the user clicked.
    QQmlExpression assign(engine.rootContext(), inPicker, QStringLiteral("currentIndex = 1"));
    assign.evaluate();
    QCOMPARE(inPicker->property("currentIndex").toInt(), 1);
    QVERIFY(ctl.inputIndex() != 1);
    ctl.refreshDevices();
    QTRY_COMPARE(inPicker->property("currentIndex").toInt(), ctl.inputIndex());
    const QString initialHpf = editor->property("values").toMap()
                                   .value(QStringLiteral("hpf")).toString();
    QCOMPARE(initialHpf, QStringLiteral("85"));

    // Drag the high-pass knob upward: 40 px of the 140 px full sweep raises it.
    const QPointF knobCentre = hpfKnob->mapToScene(QPointF(hpfKnob->width() / 2, 43));
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, knobCentre.toPoint());
    QTest::mouseMove(window, knobCentre.toPoint() - QPoint(0, 40));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier,
                        knobCentre.toPoint() - QPoint(0, 40));
    QTest::qWait(50);
    const QString draggedHpf = editor->property("values").toMap()
                                   .value(QStringLiteral("hpf")).toString();
    QVERIFY2(draggedHpf.toDouble() > initialHpf.toDouble(),
             qPrintable(QStringLiteral("knob drag left highpass at ") + draggedHpf));

    // Click on the threshold slider's track near its right side.
    const QPointF sliderPoint = thresholdSlider->mapToScene(
        QPointF(thresholdSlider->width() * 0.75, thresholdSlider->height() - 8));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, sliderPoint.toPoint());
    QTest::qWait(50);
    const QString slidThreshold = editor->property("values").toMap()
                                      .value(QStringLiteral("threshold")).toString();
    QVERIFY2(slidThreshold != QLatin1String("-22.0"),
             qPrintable(QStringLiteral("slider click left threshold at ") + slidThreshold));

    // Flip the de-esser switch off: its knobs dim and the saved value goes to 0.
    const QPointF switchCentre = deessSwitch->mapToScene(
        QPointF(deessSwitch->width() / 2, deessSwitch->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, switchCentre.toPoint());
    QTest::qWait(50);
    QCOMPARE(editor->property("values").toMap().value(QStringLiteral("deess")).toString(),
             QStringLiteral("0.0"));
    QQuickItem *deessKnob = findByName(window->contentItem(), QStringLiteral("knob-deess"));
    QVERIFY(deessKnob);
    QVERIFY2(!deessKnob->property("enabledFlag").toBool(),
             "the de-ess knob stayed enabled with the switch off");

    // Save & use: what the controls hold is what reaches the CLI.
    QList<QQuickItem *> buttons;
    collectByProperties(window->contentItem(), &buttons,
                        {QStringLiteral("label"), QStringLiteral("primary")});
    QQuickItem *saveAndUse = nullptr;
    for (QQuickItem *button : buttons)
        if (button->property("label").toString() == QLatin1String("save"))
            saveAndUse = button;
    QVERIFY2(saveAndUse, "no save button in the editor");
    const QPointF buttonCentre = saveAndUse->mapToScene(
        QPointF(saveAndUse->width() / 2, saveAndUse->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, buttonCentre.toPoint());
    QTest::qWait(200);

    QString saveLine;
    for (const QString &line : recordedCalls(binCalls))
        if (line.endsWith(QLatin1String("--save-preset")))
            saveLine = line;
    QVERIFY2(!saveLine.isEmpty(), qPrintable(recordedCalls(binCalls).join(QLatin1Char('|'))));
    QVERIFY2(saveLine.contains(QStringLiteral("--hpf " ) + draggedHpf), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--threshold ") + slidThreshold), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--deess 0.0")), qPrintable(saveLine));
}

void QmlWiringTests::presetSelectionLoadsItsValuesAndGreysUnsupportedStages()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString ctlCalls;
    const QString stub = stubCtl(dir, &ctlCalls);
    QVERIFY(!stub.isEmpty());
    const QString binCalls = dir.filePath(QStringLiteral("bin-calls.log"));
    const QString binStub = dir.filePath(QStringLiteral("speechfit"));
    {
        QFile file(binStub);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
        file.write(QStringLiteral("#!/bin/sh\n"
                                  "printf '%s\\n' \"$*\" >> %1\n"
                                  "case \"$*\" in\n"
                                  "  *--get-values*)\n"
                                  "    if [ \"$2\" = la2a ]; then\n"
                                  "      echo 'hpf = 85'; echo 'deess = 4.0'; echo 'gate = -90';\n"
                                  "      echo 'release_tail = 1500'; echo 'threshold = -26.0';\n"
                                  "    else\n"
                                  "      echo 'hpf = 110'; echo 'deess = 0.0'; echo 'gate = -55';\n"
                                  "      echo 'release_tail = 0'; echo 'threshold = -24.0';\n"
                                  "    fi ;;\n"
                                  "  --get-user) echo 'hpf = 120'; echo 'deess = 7.0'; "
                                  "echo 'gate = -55'; echo 'release_tail = 0' ;;\n"
                                  "  *--save-preset*) echo \"saved preset $2\" ;;\n"
                                  "  *--reset-preset*) echo \"reset preset $2\" ;;\n"
                                  "esac\n").arg(binCalls).toUtf8());
        file.close();
        file.setPermissions(file.permissions() | QFile::ExeOwner);
    }

    Ctl ctl(stub, binStub);
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.scanning(), 5000);
    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), false);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));
    if (engine.rootObjects().isEmpty())
        QFAIL("the window failed to load (see the warnings above)");

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 840);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    QList<QQuickItem *> editors;
    collectByProperties(window->contentItem(), &editors, {QStringLiteral("fieldModel")});
    QCOMPARE(editors.size(), 1);
    QQuickItem *editor = editors.first();

    // Pick the LA-2A preset: the controls reload with its values, and the gate
    // it does not use is off and greyed out; the two-stage release it does use
    // stays on. Built-in presets are adjustable now, not read-only.
    ctl.selectPreset(QStringLiteral("la2a"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        editor->property("values").toMap().value(QStringLiteral("threshold")).toString()
            == QLatin1String("-26.0"), 5000);
    QCOMPARE(editor->property("values").toMap().value(QStringLiteral("hpf")).toString(),
             QStringLiteral("85"));
    QCOMPARE(editor->property("values").toMap().value(QStringLiteral("release_tail")).toString(),
             QStringLiteral("1500"));

    QQuickItem *gateSwitch = findByName(window->contentItem(), QStringLiteral("switch-gate"));
    QQuickItem *tailSwitch = findByName(window->contentItem(), QStringLiteral("switch-tail"));
    QQuickItem *hpfKnob = findByName(window->contentItem(), QStringLiteral("knob-hpf"));
    QQuickItem *gateSlider = findByName(window->contentItem(), QStringLiteral("slider-gate"));
    QQuickItem *thresholdSlider = findByName(window->contentItem(),
                                             QStringLiteral("slider-threshold"));
    QVERIFY(gateSwitch && tailSwitch && hpfKnob && gateSlider && thresholdSlider);
    QVERIFY2(!gateSwitch->property("checked").toBool(), "the LA-2A gate should show off");
    QVERIFY2(!gateSlider->property("enabledFlag").toBool(),
             "an unsupported stage (gate) must be greyed out");
    QVERIFY2(thresholdSlider->property("enabledFlag").toBool(),
             "a compressor parameter the preset provides must stay lit");
    QVERIFY2(tailSwitch->property("checked").toBool(), "the LA-2A two-stage release should show on");
    QVERIFY2(hpfKnob->property("enabledFlag").toBool(),
             "a parameter the preset does provide must stay lit");
    QVERIFY2(hpfKnob->property("editable").toBool(),
             "a built-in preset's knobs must be adjustable");
    QVERIFY(thresholdSlider->property("editable").toBool());

    QList<QQuickItem *> buttons;
    collectByProperties(window->contentItem(), &buttons,
                        {QStringLiteral("label"), QStringLiteral("primary")});
    QQuickItem *saveButton = nullptr;
    QQuickItem *resetButton = nullptr;
    for (QQuickItem *button : buttons) {
        if (button->property("label").toString() == QLatin1String("save"))
            saveButton = button;
        if (button->property("label").toString() == QLatin1String("reset"))
            resetButton = button;
    }
    QVERIFY(saveButton && resetButton);
    QVERIFY2(saveButton->property("enabledFlag").toBool(),
             "save must be enabled on a built-in preset");
    QVERIFY2(resetButton->property("enabledFlag").toBool(),
             "reset must be enabled on a built-in preset");

    // The values came from the CLI's own --get-values for that preset.
    bool askedLa2a = false;
    for (const QString &line : recordedCalls(binCalls))
        if (line == QLatin1String("--preset la2a --get-values"))
            askedLa2a = true;
    QVERIFY2(askedLa2a, qPrintable(recordedCalls(binCalls).join(QLatin1Char('|'))));

    // Saving an adjusted built-in preset goes through --save-preset for it.
    const QPointF saveCentre = saveButton->mapToScene(
        QPointF(saveButton->width() / 2, saveButton->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, saveCentre.toPoint());
    QTest::qWait(150);
    QString la2aSave;
    for (const QString &line : recordedCalls(binCalls))
        if (line.endsWith(QLatin1String("--save-preset")))
            la2aSave = line;
    QVERIFY2(la2aSave.startsWith(QStringLiteral("--preset la2a ")),
             qPrintable(recordedCalls(binCalls).join(QLatin1Char('|'))));

    // Back to `user`: values from --get-user, still editable.
    ctl.selectPreset(QStringLiteral("user"));
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.busy(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        editor->property("values").toMap().value(QStringLiteral("hpf")).toString()
            == QLatin1String("120"), 5000);
    QVERIFY2(hpfKnob->property("editable").toBool(),
             "the user preset controls must be draggable too");
    QVERIFY2(saveButton->property("enabledFlag").toBool(),
             "save must stay enabled on the user preset");
}

// While speechfit_stereo is a hururack slot (stub rack bin answering slot
// 2), the sink-chain in/out pickers and the device refresh must be disabled
// and dimmed with the rack hint visible — while the mic picker stays live
// (the mic chain is speechfit's own, independent of the rack). A stub rack
// bin exiting 1 leaves everything enabled, exactly as today. The rackbin
// env is unset again afterwards so the other window tests stay standalone.
void QmlWiringTests::rackedLocksRoutingPickers()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QString calls;
    const QString stub = stubCtl(dir, &calls);
    QVERIFY(!stub.isEmpty());

    // A rack binary claiming slot 2, and a rack ctl whose status keeps the
    // window's read path happy while racked.
    auto writeExe = [&dir](const QString &name, const QString &body) -> QString {
        const QString path = dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
        file.write(body.toUtf8());
        file.close();
        if (!QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) return {};
        return path;
    };
    const QString rackBin = writeExe(QStringLiteral("hururack"),
        QStringLiteral("#!/bin/sh\n"
                       "case \"$1\" in\n"
                       "  --slot-of) echo 2; exit 0 ;;\n"
                       "esac\n"
                       "exit 1\n"));
    const QString rackCtl = writeExe(QStringLiteral("hururack-ctl"),
        QStringLiteral("#!/bin/sh\n"
                       "printf '%s\\n' \"$*\" >> %1\n"
                       "case \"$1\" in\n"
                       "  status)\n"
                       "    echo 'conf:     /tmp/config/pipewire/pipewire.conf.d/90-hururack-sink.conf'\n"
                       "    echo 'target:   dryrun.sink'\n"
                       "    echo 'input:    system'\n"
                       "    echo 'bypassed: no'\n"
                       "    ;;\n"
                       "  sources) printf 'alsa_input.pci.hw-mic\\tBuilt-in Microphone\\n' ;;\n"
                       "  sinks) printf 'dryrun.sink\\tDry-run Sink\\n' ;;\n"
                       "esac\n").arg(dir.filePath(QStringLiteral("rackctl-calls.log"))));
    qputenv("SPEECHFIT_RACK_BIN", rackBin.toUtf8());
    qputenv("SPEECHFIT_RACK_CTL", rackCtl.toUtf8());

    Ctl ctl(stub, dir.filePath(QStringLiteral("no-such-binary")));
    QTRY_VERIFY_WITH_TIMEOUT(ctl.racked(), 5000);
    QCOMPARE(ctl.rackSlot(), 2);

    Meter meter(dir.filePath(QStringLiteral("no-meter-here")));
    Theme theme(dir.path());
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("ctl"), &ctl);
    engine.rootContext()->setContextProperty(QStringLiteral("meter"), &meter);
    engine.rootContext()->setContextProperty(QStringLiteral("initialShowLog"), true);
    engine.load(QUrl::fromLocalFile(QStringLiteral(SPEECHFIT_GUI_QML_DIR) + "/Main.qml"));
    QVERIFY2(!engine.rootObjects().isEmpty(), "Main.qml failed to load");
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    QVERIFY(window);
    window->resize(940, 760);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));

    QQuickItem *inPicker = findByName(window->contentItem(), QStringLiteral("inputPicker"));
    QQuickItem *outPicker = findByName(window->contentItem(), QStringLiteral("outputPicker"));
    QQuickItem *micPicker = findByName(window->contentItem(), QStringLiteral("micPicker"));
    QQuickItem *refresh = findByName(window->contentItem(), QStringLiteral("devicesRefresh"));
    QQuickItem *hint = findByName(window->contentItem(), QStringLiteral("rackHint"));
    QVERIFY2(inPicker && outPicker && micPicker && refresh && hint, "picker row not found");

    QTRY_VERIFY_WITH_TIMEOUT(!inPicker->property("enabled").toBool(), 3000);
    QVERIFY(!outPicker->property("enabled").toBool());
    QVERIFY(!refresh->property("enabled").toBool());
    QVERIFY(micPicker->property("enabled").toBool());
    QVERIFY(qAbs(inPicker->property("opacity").toDouble() - 0.45) < 0.01);
    QVERIFY(hint->property("visible").toBool());
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("slot 3")),
             qPrintable(hint->property("text").toString()));
    QVERIFY2(hint->property("text").toString().contains(QStringLiteral("hururack")),
             qPrintable(hint->property("text").toString()));

    // Stub rack bin now reports "not a slot": the lock must lift.
    QVERIFY(!writeExe(QStringLiteral("hururack"), QStringLiteral("#!/bin/sh\nexit 1\n")).isEmpty());
    ctl.refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!ctl.racked(), 6000);
    QTRY_VERIFY_WITH_TIMEOUT(inPicker->property("enabled").toBool(), 3000);
    QVERIFY(outPicker->property("enabled").toBool());
    QVERIFY(refresh->property("enabled").toBool());
    QVERIFY(!hint->property("visible").toBool());

    // Back to the suite-wide default for the tests that run after this one.
    qputenv("SPEECHFIT_RACK_BIN", "/nonexistent/hururack");
    qputenv("SPEECHFIT_RACK_CTL", "/nonexistent/hururack-ctl");
}

QTEST_MAIN(QmlWiringTests)

#include "qml_wiring_tests.moc"
