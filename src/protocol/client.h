#pragma once

#include "messages.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QQueue>
#include <QTimer>
#include <functional>
#include <memory>

namespace sl {

// This object and the transport share one event loop. Only the request path
// is serialized. Incoming events and fragments are always consumed immediately.
class Client : public QObject {
    Q_OBJECT
public:
    explicit Client(QObject *parent = nullptr);
    void start();
    void stop();
    void receive(const QByteArray &bytes);
    void setRates(const Rates &target);
    void readParameters();
    void writeParameters(const Values &values);
    void resetQos();
    void echo(const QByteArray &data);
    LinkStats stats() const;
    qint64 elapsedUs() const { return m_clock.nsecsElapsed() / 1000; }
    qint64 hostStartUs() const { return m_hostStartUs; }
    bool ready() const { return m_live; }

signals:
    void transmit(const QByteArray &bytes);
    void linkFailure(const QString &message);
    void sessionEnded(const QString &message);
    void notice(const QString &message, bool error);
    void helloReady(const sl::HelloInfo &info);
    void identityReady(const sl::Identity &identity);
    void stateReady(const sl::ConfigState &state);
    void catalogReady(quint32 hash, const sl::Channels &channels);
    void ratesDone(const sl::Rates &actual, bool ok, const QString &message);
    void schemaReady(quint32 hash, const sl::Parameters &parameters);
    void idsReady(const sl::StableIds &ids);
    void valuesReady(const sl::Values &values);
    void parametersDone(bool ok, const QString &message);
    void samplesReceived(const sl::Samples &samples);

private:
    struct Reply {
        Status status = Status::InternalError;
        QByteArray body;
        bool more = false;
        QString error;
        bool ok() const { return status == Status::Ok && error.isEmpty(); }
    };
    using Callback = std::function<void(const Reply &)>;
    struct Request {
        Frame frame;
        Callback callback;
        qint64 deadline = 0;
        bool retried = false;
        bool accepted = false;
    };
    enum class Listing { Catalog, Schema, StableIds, Reconcile };
    struct Pages;

    void enqueue(quint8 service, quint8 message, const QByteArray &payload, Callback callback);
    void dispatch();
    void checkDeadline();
    void response(const Frame &frame);
    void eventData(const Frame &frame);
    void finish(quint32 sequence, const Reply &reply);
    void failLink(const QString &reason);
    void handshake();
    void fetchQos();
    void fetchIdentity();
    void fetchState();
    void list(Listing kind);
    void nextPage(const std::shared_ptr<Pages> &pages);
    void listError(Listing kind, const QString &message);
    void listed(const Pages &pages);
    void updateRates(const Rates &target);
    void subscribe(const Rates &target);
    void finishRates(bool ok, const QString &message);
    void uncertainRates(const QString &message);
    void readChunk(qsizetype start);
    void finishParameters(bool ok, const QString &message);

    QTimer *m_tick;
    QElapsedTimer m_clock;
    qint64 m_hostStartUs = 0;
    qint64 m_nextQos = 0;
    int m_qosMisses = 0;
    bool m_active = false;
    bool m_live = false;
    bool m_changingRates = false;
    bool m_editing = false;
    bool m_readAfterWrite = false;
    bool m_haveSchema = false;
    quint32 m_nextSequence = 0;
    FrameDecoder m_decoder;
    QQueue<Request> m_queue;
    QHash<quint32, Request> m_pending;
    LinkStats m_stats;
    QHash<quint16, quint32> m_sequences;
    quint32 m_catalogHash = 0;
    QHash<quint16, Channel> m_channels;
    Rates m_rates;
    QString m_reconcileError;
    quint32 m_layoutHash = 0;
    QHash<quint16, Parameter> m_parameters;
    QList<quint16> m_readable;
    Values m_readBuffer;
};
} // namespace sl
