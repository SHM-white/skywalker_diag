#pragma once

#include "frame.h"

#include <QMap>
#include <QMetaType>
#include <QString>
#include <QtEndian>

namespace sl {
namespace System {
inline constexpr quint8 Id = 0x00;
enum Message : quint8 { Hello = 1, QosGet, QosReset, Echo };
}
namespace Config {
inline constexpr quint8 Id = 0x02;
enum Message : quint8 { Schema = 1, Read, Write, Save, Load, State, Identity, StableIds };
}
namespace Telemetry {
inline constexpr quint8 Id = 0x04;
enum Message : quint8 { List = 0x10, Subscribe, Data, Cancel, CancelAll };
}

enum class Status : quint16 {
    Ok = 0, Accepted = 1, BadLength = 0x0101, BadKind = 0x0102, BadFlags = 0x0103,
    UnsupportedService = 0x0104, UnsupportedMessage = 0x0105, Busy = 0x0106,
    Conflict = 0x0107, InvalidArgument = 0x0108, NotFound = 0x0109,
    TypeMismatch = 0x010a, OutOfRange = 0x010b, StorageError = 0x010c,
    CalibrationError = 0x010d, InternalError = 0x01ff
};
enum class Type : quint8 { Float = 1, Int = 2, UInt = 3, Bool = 4 };
inline constexpr quint16 EndCursor = 0xffff;
inline constexpr int MaxRate = 1000;
inline constexpr int TotalRate = 8000;
inline constexpr int MaxSamples = 16;
inline constexpr int MaxSubscriptionItems = (MaxPayload - 5) / 4;
inline constexpr int MaxWriteItems = (MaxPayload - 5) / 8;
inline constexpr int MaxReadItems = (MaxPayload - 2 - 5) / 8;

QString statusText(Status status);
QString typeText(Type type);
QString hex32(quint32 value);
quint8 valueSize(Type type);
QString numberText(Type type, double value);
bool parseNumber(const QString &text, Type type, double &out);
bool validRate(int rate, int maximum);

struct HelloInfo {
    quint8 version = 0;
    quint8 qosCount = 0;
    quint16 maxPayload = 0;
    quint32 caps = 0;
    quint8 txSlots = 0;
    quint8 requestCache = 0;
    quint16 options = 0;
};

struct Qos {
    quint32 rxFrames = 0;
    quint32 rxErrors = 0;
    quint32 txFrames = 0;
    quint32 txDrops = 0;
    quint32 txQueueDrops = 0;
    quint32 uartTxErrors = 0;
    quint32 uartTxAborts = 0;
    quint32 uartTxCompleted = 0;
    bool hasExtended = false;
};

struct ConfigState {
    quint8 version = 0;
    quint8 flags = 0;
    quint16 compatibility = 0;
    quint32 application = 0;
    quint32 generation = 0;
    quint32 savedGeneration = 0;
    quint32 storageRevision = 0;
    quint16 lastLoad = 0;
    quint16 lastSave = 0;
    quint16 loaded = 0;
    quint16 defaulted = 0;
    quint16 ignored = 0;
    quint16 count = 0;
};

struct Identity {
    quint8 version = 0;
    bool valid = false;
    quint16 storageStatus = 0;
    quint32 revision = 0;
    QByteArray serial;
};

struct Channel {
    quint16 index = 0;
    Type type = Type::Float;
    quint16 maxHz = 0;
    quint16 currentHz = 0;
    quint8 subscriptionVersion = 2;
    QString name;
    QString unit;
};

struct Parameter {
    quint16 index = 0;
    Type type = Type::UInt;
    bool registered = false;
    QString name;
    double initial = 0;
    double minimum = 0;
    double maximum = 0;
};

struct Value {
    quint16 index = 0;
    Type type = Type::UInt;
    double value = 0;
};

struct Sample {
    quint16 index = 0;
    Type type = Type::Float;
    bool valid = false;
    quint32 sequence = 0;
    quint64 sampleUs = 0;
    double value = 0;
    // Local monotonic session time and corresponding UTC time at reception.
    qint64 elapsedUs = 0;
    qint64 hostUs = 0;
};

using Channels = QList<Channel>;
using Parameters = QList<Parameter>;
using Values = QList<Value>;
using Samples = QList<Sample>;
using Rates = QMap<quint16, quint16>;
using StableIds = QMap<quint16, quint32>;

struct LinkStats {
    Qos qos;
    DecodeStats decoder;
    quint64 gaps = 0;
    quint64 duplicates = 0;
    quint64 outOfOrder = 0;
    quint64 invalid = 0;
    quint64 badPayloads = 0;
    quint64 retries = 0;
    quint64 timeouts = 0;
    quint64 unmatched = 0;
    quint64 events = 0;
};

class Writer {
public:
    QByteArray data;
    Writer &u8(quint8 v) { data.append(char(v)); return *this; }
    Writer &u16(quint16 v) { return integer(v); }
    Writer &u32(quint32 v) { return integer(v); }
    Writer &u64(quint64 v) { return integer(v); }
    Writer &bytes(const QByteArray &v) { data.append(v); return *this; }
    Writer &number(Type type, double value);
    Writer &item(const Value &value);

private:
    template<typename T> Writer &integer(T v)
    {
        char encoded[sizeof(T)];
        qToLittleEndian<T>(v, encoded);
        data.append(encoded, sizeof(T));
        return *this;
    }
};

class Reader {
public:
    // The caller owns the backing buffer throughout this reader's lifetime.
    explicit Reader(QByteArrayView input) : m_input(input) {}
    bool ok() const { return m_ok; }
    bool done() const { return m_ok && m_pos == m_input.size(); }
    qsizetype left() const { return m_input.size() - m_pos; }
    void require(bool condition) { m_ok = m_ok && condition; }
    quint8 u8();
    quint16 u16() { return integer<quint16>(); }
    quint32 u32() { return integer<quint32>(); }
    quint64 u64() { return integer<quint64>(); }
    QByteArray bytes(qsizetype length);
    QString text(quint8 length);
    double number(Type type);
    Value item();

private:
    template<typename T> T integer()
    {
        require(left() >= qsizetype(sizeof(T)));
        if (!ok())
            return 0;
        const T result = qFromLittleEndian<T>(m_input.data() + m_pos);
        m_pos += sizeof(T);
        return result;
    }
    QByteArrayView m_input;
    qsizetype m_pos = 0;
    bool m_ok = true;
};

inline Qos readQos(Reader &r)
{
    Qos qos{r.u32(), r.u32(), r.u32(), r.u32()};
    if (r.left() >= 16) {
        qos.txQueueDrops = r.u32();
        qos.uartTxErrors = r.u32();
        qos.uartTxAborts = r.u32();
        qos.uartTxCompleted = r.u32();
        qos.hasExtended = true;
    }
    return qos;
}

QByteArray packChannel(const Channel &entry);
Channel readChannel(Reader &r);
QByteArray packParameter(const Parameter &entry);
Parameter readParameter(Reader &r);
QByteArray packData(quint32 hash, quint64 encodeUs, const Samples &samples);
bool readData(QByteArrayView payload, quint32 &hash, quint64 &encodeUs, Samples &samples);

} // namespace sl

Q_DECLARE_METATYPE(sl::HelloInfo)
Q_DECLARE_METATYPE(sl::Identity)
Q_DECLARE_METATYPE(sl::ConfigState)
Q_DECLARE_METATYPE(sl::Channel)
Q_DECLARE_METATYPE(sl::Parameter)
Q_DECLARE_METATYPE(sl::Value)
Q_DECLARE_METATYPE(sl::Sample)
Q_DECLARE_METATYPE(sl::LinkStats)
