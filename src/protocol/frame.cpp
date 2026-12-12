#include "frame.h"

#include "cobs.h"
#include "crc32.h"
#include <QtEndian>
#include <utility>

namespace sl {
namespace {
bool validHeader(quint8 kind, quint8 flags, qsizetype size)
{
    return kind <= quint8(Kind::Event) && (flags & ~More) == 0 && size <= MaxPayload
        && (kind != quint8(Kind::Response) || size >= 2);
}
}

QByteArray encodeFrame(const Frame &frame)
{
    if (!validHeader(quint8(frame.kind), frame.flags, frame.payload.size()))
        return {};
    QByteArray raw(HeaderSize, char(0));
    raw[0] = char(Magic);
    raw[1] = char(Version);
    raw[2] = char(frame.kind);
    raw[3] = char(frame.flags);
    raw[4] = char(frame.service);
    raw[5] = char(frame.message);
    qToLittleEndian<quint16>(quint16(frame.payload.size()), raw.data() + 6);
    qToLittleEndian<quint32>(frame.sequence, raw.data() + 8);
    raw.append(frame.payload);
    const quint32 checksum = crc32(raw);
    const auto offset = raw.size();
    raw.resize(offset + 4);
    qToLittleEndian<quint32>(checksum, raw.data() + offset);

    QByteArray wire;
    wire.reserve(MaxWire);
    wire.append(char(0)).append(cobsEncode(raw)).append(char(0));
    return wire;
}

void FrameDecoder::reset()
{
    m_collecting = false;
    m_block.clear();
    m_stats = {};
}

QList<Frame> FrameDecoder::feed(QByteArrayView chunk)
{
    QList<Frame> frames;
    for (const char byte : chunk) {
        if (byte == 0) {
            if (m_collecting && !m_block.isEmpty()) {
                Frame frame;
                if (unpack(frame)) {
                    ++m_stats.frames;
                    frames.append(std::move(frame));
                }
            }
            // The trailing delimiter can also serve as the next boundary.
            m_block.resize(0);
            m_collecting = true;
        } else if (m_collecting) {
            if (m_block.size() == MaxBlock) {
                ++m_stats.oversized;
                m_block.resize(0);
                m_collecting = false;
            } else {
                m_block.append(byte);
            }
        }
    }
    return frames;
}

bool FrameDecoder::unpack(Frame &frame)
{
    QByteArray raw;
    if (!cobsDecode(m_block, raw)) {
        ++m_stats.cobs;
        return false;
    }
    if (raw.size() < HeaderSize + 4 || raw.size() > MaxRaw) {
        ++m_stats.malformed;
        return false;
    }
    const char *p = raw.constData();
    const quint16 len = qFromLittleEndian<quint16>(p + 6);
    if (quint8(p[0]) != Magic || quint8(p[1]) != Version || raw.size() != HeaderSize + len + 4
        || !validHeader(quint8(p[2]), quint8(p[3]), len)) {
        ++m_stats.malformed;
        return false;
    }
    if (crc32(QByteArrayView(p, HeaderSize + len)) != qFromLittleEndian<quint32>(p + HeaderSize + len)) {
        ++m_stats.crc;
        return false;
    }
    frame.kind = Kind(quint8(p[2]));
    frame.flags = quint8(p[3]);
    frame.service = quint8(p[4]);
    frame.message = quint8(p[5]);
    frame.sequence = qFromLittleEndian<quint32>(p + 8);
    frame.payload = QByteArray(p + HeaderSize, len);
    return true;
}
} // namespace sl
