#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QList>

namespace sl {
inline constexpr quint8 Magic = 0xa5;
inline constexpr quint8 Version = 2;
inline constexpr quint8 More = 1;
inline constexpr int MaxPayload = 480;
inline constexpr int HeaderSize = 12;
inline constexpr int MaxRaw = 496;
inline constexpr int MaxBlock = 498;
inline constexpr int MaxWire = 500;

enum class Kind : quint8 { Request = 0, Response = 1, Event = 2 };

struct Frame {
    Kind kind = Kind::Request;
    quint8 flags = 0;
    quint8 service = 0;
    quint8 message = 0;
    quint32 sequence = 0;
    QByteArray payload;
};

struct DecodeStats {
    quint64 frames = 0;
    quint64 cobs = 0;
    quint64 crc = 0;
    quint64 malformed = 0;
    quint64 oversized = 0;

    quint64 errors() const { return cobs + crc + malformed + oversized; }
};

// Returns an empty byte array if the frame cannot be put on the wire.
QByteArray encodeFrame(const Frame &frame);

class FrameDecoder {
public:
    QList<Frame> feed(QByteArrayView chunk);
    const DecodeStats &stats() const { return m_stats; }
    void reset();

private:
    bool unpack(Frame &frame);
    bool m_collecting = false;
    QByteArray m_block;
    DecodeStats m_stats;
};
} // namespace sl
