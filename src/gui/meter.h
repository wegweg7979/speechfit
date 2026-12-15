// Reads the meter file the plugin publishes (src/speechfit_dsp.h, SfMeter).
//
// The writer is the plugin inside PipeWire's process; this side only maps the
// same file and reads it, so nothing here can disturb the audio. A stale or
// missing file is a state of its own -- "the chain is not running" and "nothing
// is playing through it" are different answers, and the pane says which.
#pragma once

#include <QFile>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include "speechfit_dsp.h"

class Meter : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString media READ media WRITE setMedia NOTIFY mediaChanged)
    Q_PROPERTY(QString path READ path NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool live READ live NOTIFY changed)

    Q_PROPERTY(double inPeakDb READ inPeakDb NOTIFY changed)
    Q_PROPERTY(double inRmsDb READ inRmsDb NOTIFY changed)
    Q_PROPERTY(double outPeakDb READ outPeakDb NOTIFY changed)
    Q_PROPERTY(double outRmsDb READ outRmsDb NOTIFY changed)
    Q_PROPERTY(double gateAvgDb READ gateAvgDb NOTIFY changed)
    Q_PROPERTY(double gatePeakDb READ gatePeakDb NOTIFY changed)
    Q_PROPERTY(double compAvgDb READ compAvgDb NOTIFY changed)
    Q_PROPERTY(double compPeakDb READ compPeakDb NOTIFY changed)
    Q_PROPERTY(double deessAvgDb READ deessAvgDb NOTIFY changed)
    Q_PROPERTY(double deessPeakDb READ deessPeakDb NOTIFY changed)
    Q_PROPERTY(double limiterAvgDb READ limiterAvgDb NOTIFY changed)
    Q_PROPERTY(double limiterPeakDb READ limiterPeakDb NOTIFY changed)
    Q_PROPERTY(double compThresholdDb READ compThresholdDb NOTIFY changed)
    Q_PROPERTY(double gateThresholdDb READ gateThresholdDb NOTIFY changed)
    Q_PROPERTY(double ceilingDb READ ceilingDb NOTIFY changed)
    Q_PROPERTY(int channels READ channels NOTIFY changed)
    Q_PROPERTY(int sampleRate READ sampleRate NOTIFY changed)
    // Peak hold for the in/out bars: the meter pane cannot show a 20 ms peak
    // that has already gone by the time it repaints 50 ms later.
    Q_PROPERTY(double heldInPeakDb READ heldInPeakDb NOTIFY changed)
    Q_PROPERTY(double heldOutPeakDb READ heldOutPeakDb NOTIFY changed)

public:
    explicit Meter(const QString &explicitPath = {}, QObject *parent = nullptr);
    ~Meter() override;

    QString media() const { return m_media; }
    void setMedia(const QString &media);

    QString path() const { return m_path; }
    QString state() const { return m_state; }
    bool live() const { return m_live; }
    double inPeakDb() const { return m_meter.in_peak_db; }
    double inRmsDb() const { return m_meter.in_rms_db; }
    double outPeakDb() const { return m_meter.out_peak_db; }
    double outRmsDb() const { return m_meter.out_rms_db; }
    double gateAvgDb() const { return m_meter.gate_avg_db; }
    double gatePeakDb() const { return m_meter.gate_peak_db; }
    double compAvgDb() const { return m_meter.comp_avg_db; }
    double compPeakDb() const { return m_meter.comp_peak_db; }
    double deessAvgDb() const { return m_meter.deess_avg_db; }
    double deessPeakDb() const { return m_meter.deess_peak_db; }
    double limiterAvgDb() const { return m_meter.lim_avg_db; }
    double limiterPeakDb() const { return m_meter.lim_peak_db; }
    double compThresholdDb() const { return m_meter.comp_thresh_db; }
    double gateThresholdDb() const { return m_meter.gate_thresh_db; }
    double ceilingDb() const { return m_meter.lim_ceiling_db; }
    int channels() const { return m_meter.ch; }
    int sampleRate() const { return m_meter.fs; }
    double heldInPeakDb() const { return m_heldInPeakDb; }
    double heldOutPeakDb() const { return m_heldOutPeakDb; }

    // The path the plugin writes for a chain class, so the window and the plugin
    // cannot disagree about the name: $SPEECHFIT_METER, else the runtime dir.
    static QString pathForMedia(const QString &media);
    // A publish is "live" while its sequence number is still moving.
    static bool isLive(quint32 sequence, qint64 lastChangeMs, qint64 nowMs);

signals:
    void mediaChanged();
    void changed();

private slots:
    void poll();

private:
    void closeFile();
    bool openFile();

    QString m_media = QStringLiteral("sink");
    QString m_explicitPath;
    QString m_path;
    QString m_state = QStringLiteral("off");
    QFile m_file;
    SfMeter m_meter{};
    quint32 m_sequence = 0;
    qint64 m_lastChangeMs = 0;
    qint64 m_beatMs = 0;
    bool m_live = false;
    bool m_haveSequence = false;
    double m_heldInPeakDb = -120.0;
    double m_heldOutPeakDb = -120.0;
    QTimer m_poll;
};
