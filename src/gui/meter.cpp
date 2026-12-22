#include "meter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>
#include <cstring>

namespace {

/* How long a publish stays "current": the plugin publishes every ~80 ms, so
 * half a second means the chain really did stop rather than glitch. */
constexpr qint64 kLiveWindowMs = 600;
/* Peak hold decay per poll, at 20 polls a second: about 30 dB/s, slow enough to
 * read, fast enough to follow a fade. */
constexpr double kHoldDecayDb = 1.5;

}  // namespace

Meter::Meter(const QString &explicitPath, QObject *parent) : QObject(parent), m_explicitPath(explicitPath)
{
    m_poll.setInterval(50);
    connect(&m_poll, &QTimer::timeout, this, &Meter::poll);

    // The config hardly ever changes, so it is read on its own slow timer rather
    // than 20 times a second.
    m_configPoll.setInterval(1000);
    connect(&m_configPoll, &QTimer::timeout, this, &Meter::pollConfig);

    if (!m_explicitPath.isEmpty()) {
        m_path = m_explicitPath;
    } else {
        m_path = pathForMedia(m_media);
        m_configPath = configForMedia(m_media);
    }
    m_poll.start();
    // Tests pass an explicit meter path and no config: the config check then says
    // nothing rather than comparing against a file nobody asked for.
    if (!m_configPath.isEmpty()) {
        m_configPoll.start();
        pollConfig();
    }
    poll();
}

Meter::~Meter() = default;

QString Meter::pathForMedia(const QString &media)
{
    const QString explicitPath = qEnvironmentVariable("SPEECHFIT_METER");
    if (!explicitPath.isEmpty())
        return explicitPath;

    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        return {};
    const QString name = (media == QLatin1String("mic")) ? QStringLiteral("speechfit-meter-mic")
                                                        : QStringLiteral("speechfit-meter-sink");
    return runtime + QLatin1Char('/') + name;
}

QString Meter::configForMedia(const QString &media)
{
    const QString override = qEnvironmentVariable("SPEECHFIT_CONFIG");
    if (!override.isEmpty())
        return override;

    const QString configHome = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    if (configHome.isEmpty())
        return {};
    const QString name = (media == QLatin1String("mic"))
                             ? QStringLiteral("90-speechfit-mic.conf")
                             : QStringLiteral("90-speechfit-sink.conf");
    return configHome + QStringLiteral("/pipewire/pipewire.conf.d/") + name;
}

QString Meter::compareConfig(const QString &configText, const SfMeter &meter)
{
    // The control block is a list of `index = value` pairs. It can be spread over
    // lines or written on one, so this takes the block's text (brace matching, not
    // line matching) and scans the pairs in it. Nothing outside it is compared:
    // `audio.channels = 2` is not a control.
    static const QRegularExpression blockStart(QStringLiteral(R"re(control\s*=\s*\{)re"));
    static const QRegularExpression pair(QStringLiteral(R"re(([0-9]+)\s*=\s*(-?[0-9]*\.?[0-9]+))re"));

    const auto start = blockStart.match(configText);
    if (!start.hasMatch())
        return QStringLiteral("no control values in the config");

    const int from = start.capturedEnd();
    int depth = 1;
    int i = from;
    while (i < configText.size() && depth > 0) {
        if (configText.at(i) == QLatin1Char('{'))
            depth++;
        else if (configText.at(i) == QLatin1Char('}'))
            depth--;
        i++;
    }
    const QString block = configText.mid(from, i - from);

    int compared = 0;
    int wrong = 0;
    QString first;
    auto it = pair.globalMatch(block);
    while (it.hasNext()) {
        const auto match = it.next();
        const int index = match.captured(1).toInt();
        const double wanted = match.captured(2).toDouble();
        if (index < 0 || index >= SF_METER_PARAMS)
            continue;  // the sample rate is deliberately left alone
        compared++;
        const double running = meter.applied[index];
        const double delta = wanted > running ? wanted - running : running - wanted;
        if (delta > 0.01) {
            wrong++;
            if (first.isEmpty())
                first = QStringLiteral("control %1 is %2 in the config, the chain is running %3")
                            .arg(index)
                            .arg(wanted, 0, 'g', 4)
                            .arg(running, 0, 'g', 4);
        }
    }

    if (compared == 0)
        return QStringLiteral("no control values in the config");
    if (wrong == 0)
        return {};
    if (wrong == 1)
        return first;
    return QStringLiteral("%1 (and %2 more)").arg(first).arg(wrong - 1);
}

void Meter::pollConfig()
{
    bool present = false;
    bool compared = false;
    bool matches = false;
    QString detail;

    if (!m_configPath.isEmpty()) {
        QFile config(m_configPath);
        if (config.open(QIODevice::ReadOnly)) {
            present = true;
            const QString text = QString::fromUtf8(config.readAll());
            // Only judge the config once a chain has published what it was given;
            // with no publish there is nothing on the other side of the comparison.
            compared = m_meter.magic == SF_METER_MAGIC;
            if (compared) {
                detail = compareConfig(text, m_meter);
                matches = detail.isEmpty();
                if (!matches)
                    detail = QStringLiteral("the config and the running chain disagree: ") + detail;
            }
        }
    }

    if (present == m_configPresent && compared == m_configCompared && matches == m_configMatches
        && detail == m_configDetail)
        return;
    m_configPresent = present;
    m_configCompared = compared;
    m_configMatches = matches;
    m_configDetail = detail;
    emit changed();
}

bool Meter::isLive(quint32 sequence, qint64 lastChangeMs, qint64 nowMs)
{
    Q_UNUSED(sequence);
    if (lastChangeMs <= 0)
        return false;
    return nowMs - lastChangeMs <= kLiveWindowMs;
}

void Meter::setMedia(const QString &media)
{
    const QString wanted = (media == QLatin1String("mic")) ? QStringLiteral("mic")
                                                          : QStringLiteral("sink");
    if (wanted == m_media)
        return;
    m_media = wanted;
    closeFile();
    m_haveSequence = false;
    m_sequence = 0;
    m_lastChangeMs = 0;
    m_live = false;
    m_state = QStringLiteral("off");
    if (m_explicitPath.isEmpty()) {
        m_path = pathForMedia(m_media);
        m_configPath = configForMedia(m_media);
        if (!m_configPoll.isActive() && !m_configPath.isEmpty())
            m_configPoll.start();
    }
    emit mediaChanged();
    emit changed();
    poll();
    if (!m_configPath.isEmpty())
        pollConfig();
}

void Meter::closeFile()
{
    if (m_file.isOpen())
        m_file.close();
}

bool Meter::openFile()
{
    if (m_path.isEmpty())
        return false;
    m_file.setFileName(m_path);
    return m_file.open(QIODevice::ReadOnly);
}

void Meter::poll()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (!m_file.isOpen() && !openFile())
        m_state = QStringLiteral("off");  // no file: the plugin never published

    SfMeter fresh{};
    bool got = false;
    // The writer bumps seq (odd) before publishing and again (even) after, so a
    // snapshot read mid-publish is torn. Read until a stable even sequence
    // shows up rather than displaying half of one publish and half of the
    // next; the odd window is microseconds per ~80 ms publish, so three tries
    // is far more than enough, and if the file ever stays odd the poll below
    // treats it as not got.
    for (int attempt = 0; attempt < 3 && m_file.isOpen(); ++attempt) {
        fresh = SfMeter{};
        if (!m_file.seek(0)
            || m_file.read(reinterpret_cast<char *>(&fresh), sizeof(fresh))
                   != static_cast<qint64>(sizeof(fresh))
            || fresh.magic != SF_METER_MAGIC) {
            // Removed, truncated or not ours: try again from a clean handle next
            // time rather than reporting the last good values for ever.
            closeFile();
            break;
        }
        if ((fresh.seq & 1u) == 0) {
            got = true;
            break;
        }
    }

    const bool wasLive = m_live;
    const QString wasState = m_state;
    const SfMeter before = m_meter;

    if (!got) {
        m_meter = SfMeter{};
        m_live = false;
        // A file that exists but is not a meter (truncated, someone else's) is a
        // different answer from "the plugin never published": say which.
        m_state = QFileInfo::exists(m_path) ? QStringLiteral("unknown") : QStringLiteral("off");
    } else {
        m_meter = fresh;
        if (!m_haveSequence || fresh.seq != m_sequence) {
            m_sequence = fresh.seq;
            m_lastChangeMs = now;
            m_haveSequence = true;
        }
        // `active` says the plugin is instantiated; the sequence moving says it
        // is still processing. Quiet audio keeps publishing, so a stalled
        // sequence really does mean the chain went away.
        m_live = fresh.active != 0;
        if (m_live && !isLive(m_sequence, m_lastChangeMs, now))
            m_state = QStringLiteral("stalled");
        else if (m_live)
            m_state = m_meter.in_peak_db < -80.0f ? QStringLiteral("silent")
                                                 : QStringLiteral("live");
        else
            m_state = QStringLiteral("stopped");
        if (m_live) {
            if (m_meter.in_peak_db > m_heldInPeakDb)
                m_heldInPeakDb = m_meter.in_peak_db;
            else
                m_heldInPeakDb = std::max(-120.0, m_heldInPeakDb - kHoldDecayDb);
            if (m_meter.out_peak_db > m_heldOutPeakDb)
                m_heldOutPeakDb = m_meter.out_peak_db;
            else
                m_heldOutPeakDb = std::max(-120.0, m_heldOutPeakDb - kHoldDecayDb);
        }
    }

    if (m_live != wasLive || m_state != wasState
        || std::memcmp(&before, &m_meter, sizeof(SfMeter)) != 0)
        emit changed();
}
