#pragma once

#include "model/recorder.h"
#include "protocol/client.h"
#include "transport.h"

#include <QStringList>
#include <QTimer>

// Runs exclusively in the I/O thread. The UI never reads or writes the port.
// The epoch also protects queued UI commands from landing in a later session.
class Session final : public QObject {
    Q_OBJECT
public:
    explicit Session(Recorder *recorder, QObject *parent = nullptr);
    sl::Client *client() const { return m_client; }
    bool current(quint64 epoch) const { return epoch == m_epoch && m_client->ready(); }

    void enumerate();
    void connectDevice(bool simulated, const QString &port, int baud);
    void disconnectDevice();
    void acknowledge(quint64 epoch);
    void beginRecording(quint64 epoch, const recording::Options &options);
    void stopRecording(const QString &reason, bool error = false);

signals:
    void portsReady(const QStringList &ports);
    void reset(quint64 epoch, const QString &phase, const QString &detail, int reconnects);
    void samplesReady(quint64 epoch, const sl::Samples &samples, qint64 elapsedUs);
    void statsReady(const sl::LinkStats &stats, quint64 displayDrops);
    void recordProgress(const QString &directory, qint64 durationMs, qint64 rows, qint64 bytes);
    void recordFinished(const QString &directory, const QString &message, bool error);

private:
    void open();
    void release();
    void failure(const QString &reason);
    void scheduleFailure(const QString &reason);
    void flush();
    void flushRecording();

    Recorder *m_recorder;
    sl::Client *m_client;
    Transport *m_transport = nullptr;
    QTimer *m_retry;
    QTimer *m_flush;
    QString m_port;
    int m_baud = 921600;
    bool m_mock = true;
    bool m_wanted = false;
    int m_reconnects = 0;
    quint64 m_epoch = 0;
    quint32 m_hash = 0;
    sl::Channels m_channels;
    QString m_serial;
    sl::Samples m_display;
    bool m_inFlight = false;
    quint64 m_displayDrops = 0;
    qint64 m_lastStats = 0;

    bool m_recording = false;
    bool m_recordPending = false;
    int m_backlog = 0;
    qint64 m_originUs = 0;
    recording::Chunk m_chunk;
};
