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
    void clickingAPresetRunsIt();
    void clickingThePresetAlreadyOnDoesNothing();
    void userEditorLoadsAndSavesThroughTheCli();
};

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
                                  "  *--save-user*) echo 'saved user preset' ;;\n"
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
        if (button->property("label").toString() == QLatin1String("save & use"))
            saveAndUse = button;
    QVERIFY2(saveAndUse, "no save & use button in the editor");

    const QPointF centre = saveAndUse->mapToScene(
        QPointF(saveAndUse->width() / 2, saveAndUse->height() / 2));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
    QTest::qWait(200);

    const QStringList binLines = recordedCalls(binCalls);
    QString saveLine;
    for (const QString &line : binLines)
        if (line.endsWith(QLatin1String("--save-user")))
            saveLine = line;
    QVERIFY2(!saveLine.isEmpty(), qPrintable(binLines.join(QLatin1Char('|'))));
    QVERIFY2(saveLine.startsWith(QStringLiteral("--preset user ")), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--hpf 132")), qPrintable(saveLine));
    QVERIFY2(saveLine.contains(QStringLiteral("--ratio 4.50")), qPrintable(saveLine));
    const QStringList ctlLines = recordedCalls(ctlCalls);
    QVERIFY2(ctlLines.contains(QStringLiteral("preset user")),
             qPrintable(ctlLines.join(QLatin1Char('|'))));
}

QTEST_MAIN(QmlWiringTests)

#include "qml_wiring_tests.moc"
