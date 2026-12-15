#include "meter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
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

    if (!m_explicitPath.isEmpty()) {
        m_path = m_explicitPath;
    } else {
        m_path = pathForMedia(m_media);
    }
    m_poll.start();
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
    if (m_explicitPath.isEmpty())
        m_path = pathForMedia(m_media);
    emit mediaChanged();
    emit changed();
    poll();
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
    if (m_file.isOpen()) {
        if (m_file.seek(0) && m_file.read(reinterpret_cast<char *>(&fresh), sizeof(fresh))
                                  == static_cast<qint64>(sizeof(fresh))
            && fresh.magic == SF_METER_MAGIC) {
            got = true;
        } else {
            // Removed, truncated or not ours: try again from a clean handle next
            // time rather than reporting the last good values for ever.
            closeFile();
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
