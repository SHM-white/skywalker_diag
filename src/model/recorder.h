#pragma once

#include "protocol/messages.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QObject>

namespace recording {
struct Options {
    QString directory;
    qint64 maxMs = 0;
    qint64 maxBytes = 0;
};

struct Info {
    Options options;
    QString source;
    QString port;
    int baud = 0;
    QString serial;
    quint32 catalogHash = 0;
    sl::Channels channels;
    qint64 originUs = 0;
    qint64 hostStartUs = 0;
};

struct Chunk {
    QByteArray raw;
    sl::Samples samples;
    qint64 durationUs = 0;
};
}

// Owned by the storage event loop. Each input batch is acknowledged, including
// batches received after an I/O error, to bound the producer's queue.
class Recorder final : public QObject {
    Q_OBJECT
public:
    explicit Recorder(QObject *parent = nullptr);
    void begin(const recording::Info &info);
    void append(const recording::Chunk &batch);
    void ratesChanged(qint64 elapsedUs, const sl::Rates &rates);
    void finish(const QString &reason, bool error = false);

signals:
    void consumed();
    void progress(const QString &directory, qint64 durationMs, qint64 rows, qint64 bytes);
    void finished(const QString &directory, const QString &message, bool error);

private:
    bool metadata(const QString &state, const QString &reason);
    void storeRates(qint64 elapsedUs, const sl::Rates &rates);
    void publish();
    QString path(const QString &name) const;

    recording::Info m_info;
    QString m_directory;
    QFile m_csv;
    QFile m_bin;
    QHash<quint16, QByteArray> m_descriptions;
    QJsonArray m_history;
    qint64 m_duration = 0;
    qint64 m_rows = 0;
    qint64 m_csvBytes = 0;
    qint64 m_rawBytes = 0;
    qint64 m_lastPublish = 0;
    qint64 m_lastFlush = 0;
    bool m_running = false;
};
