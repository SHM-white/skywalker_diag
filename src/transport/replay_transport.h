#pragma once

#include "transport.h"
#include "protocol/messages.h"

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QMap>
#include <QTimer>

// CSV has no wire frames. This read-only transport exposes the decoded sample
// interface directly so recorded device timestamps and validity are exact.
class ReplayTransport final : public Transport {
    Q_OBJECT
public:
    explicit ReplayTransport(QObject *parent = nullptr);
    bool open(QString &error) override;
    void close() override;
    bool write(const QByteArray &) override { return false; }

    void load(const QString &fileName);
    void setPlaying(bool playing);
    void setSpeed(double factor);
    void seek(qint64 positionUs);

signals:
    void cleared();
    void progress(int percent);
    void indexed(const sl::Channels &channels, qint64 durationUs);
    void resetSamples();
    void samplesReady(const sl::Samples &samples);
    void positionChanged(qint64 positionUs, bool playing, bool seeking);

private:
    struct Checkpoint {
        qint64 timeUs;
        qint64 offset;
        sl::Samples previous;
    };
    enum class Phase { Closed, Indexing, Seeking, Ready };
    void work();
    void scan();
    void consume(qint64 target);
    bool next(sl::Sample &sample, sl::Channel &channel);
    void abortRead(const QString &reason);
    void restartClock();
    void publish();

    QFile *m_file;
    QTimer *m_timer;
    Phase m_phase = Phase::Closed;
    QMap<quint16, sl::Channel> m_channels;
    QHash<QString, quint16> m_names;
    QHash<quint16, sl::Sample> m_previous;
    QList<Checkpoint> m_index;
    qint64 m_fileSize = 0;
    qint64 m_line = 0;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    qint64 m_target = 0;
    qint64 m_base = 0;
    qint64 m_lastElapsed = -1;
    int m_progress = -1;
    bool m_playing = false;
    bool m_lookahead = false;
    sl::Sample m_next;
    QElapsedTimer m_clock;
    double m_speed = 1.0;
};
