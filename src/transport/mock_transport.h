#pragma once

#include "transport.h"
#include "protocol/messages.h"

#include <QElapsedTimer>
#include <QQueue>
#include <QRandomGenerator>
#include <QTimer>

class MockTransport final : public Transport {
    Q_OBJECT
public:
    explicit MockTransport(QObject *parent = nullptr);
    bool open(QString &error) override;
    void close() override;
    bool write(const QByteArray &wire) override;

private:
    struct Cached {
        sl::Frame request;
        QByteArray response;
        qint64 expires = 0;
    };
    struct Stream {
        quint32 sequence = 0;
        quint64 firstUs = 0;
        quint64 sent = 0;
    };
    void receive(const QByteArray &wire);
    void handle(const sl::Frame &request);
    sl::Status system(const sl::Frame &f, sl::Writer &out);
    sl::Status config(const sl::Frame &f, sl::Writer &out, quint8 &flags);
    sl::Status telemetry(const sl::Frame &f, sl::Writer &out, quint8 &flags);
    sl::Status page(const sl::Frame &f, sl::Writer &out, quint8 &flags) const;
    sl::Status changeConfig(sl::Reader &r, sl::Writer &out);
    void send(const QByteArray &bytes);
    void tick();
    double generate(quint16 index, double seconds);
    quint64 nowUs() const { return quint64(m_clock.nsecsElapsed() / 1000); }

    QTimer *m_timer;
    QElapsedTimer m_clock;
    QRandomGenerator m_random{0x534c0002u};
    sl::FrameDecoder m_decoder;
    sl::Channels m_channels;
    sl::Parameters m_parameters;
    QList<double> m_values;
    QList<Stream> m_streams;
    QQueue<Cached> m_cache;
    sl::Qos m_qos;
    quint32 m_generation = 0;
    quint32 m_events = 0;
    quint32 m_catalogHash = 0;
    quint32 m_layoutHash = 0;
    quint64 m_epoch = 0;
    bool m_open = false;
};
