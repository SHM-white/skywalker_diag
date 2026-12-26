#include "mock_transport.h"

#include "protocol/crc32.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace sl;

namespace {
constexpr quint32 Layout = 0x534c3202u;
constexpr quint32 Application = 0x534b5932u;
constexpr quint16 DiagModeIndex = 0;
constexpr double Tau = 6.2831853071795864769;

QByteArray responseWire(const Frame &request, Status status, const QByteArray &body = {},
                        quint8 flags = 0)
{
    Writer payload;
    payload.u16(quint16(status)).bytes(body);
    return encodeFrame({Kind::Response, flags, request.service, request.message,
                        request.sequence, payload.data});
}
}

MockTransport::MockTransport(QObject *parent)
    : Transport(parent), m_timer(new QTimer(this))
{
    m_timer->setInterval(2);
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &MockTransport::tick);

    const auto add = [this](const char *name, const char *unit, Type type, quint16 maxHz) {
        m_channels.append(Channel{quint16(m_channels.size()), type, maxHz, 0, 2,
                                  QString::fromLatin1(name), QString::fromLatin1(unit)});
    };
    add("gimbal.yaw_angle", "rad", Type::Float, 1000);
    add("gimbal.yaw_rate", "rad/s", Type::Float, 1000);
    add("gimbal.pitch_angle", "rad", Type::Float, 1000);
    add("gimbal.joint_angle", "rad", Type::Float, 1000);
    add("bigyaw.world_rate", "rad/s", Type::Float, 1000);
    add("carrier.heading", "rad", Type::Float, 500);
    add("imu.accel_norm", "m/s^2", Type::Float, 500);
    add("link.rx_errors", "-", Type::UInt, 50);
    add("imu.temperature", "degC", Type::Float, 200);
    add("supply.voltage", "V", Type::Float, 500);
    add("supply.current", "A", Type::Float, 500);
    add("board.load", "%", Type::Float, 200);
    add("clock.offset", "us", Type::Int, 500);
    add("link.online", "", Type::Bool, 100);
    add("demo.noise", "", Type::Float, 1000);
    add("demo.square", "", Type::Bool, 1000);
    for (int i = 0; i < 4; ++i)
        add(qPrintable(QStringLiteral("swerve.steer%1_angle").arg(i)), "rad", Type::Float, 500);
    for (int i = 0; i < 4; ++i)
        add(qPrintable(QStringLiteral("swerve.drive%1_vel").arg(i)), "rad/s", Type::Float, 500);
    add("motor.bigyaw_torque", "Nm", Type::Float, 500);
    add("motor.yaw_vel", "rad/s", Type::Float, 1000);
    add("motor.pitch_vel", "rad/s", Type::Float, 1000);
    add("shooter.fric_l_vel", "rad/s", Type::Float, 200);
    add("shooter.fric_r_vel", "rad/s", Type::Float, 200);
    add("shooter.dial_vel", "rad/s", Type::Float, 200);
    add("vehicle.motor_status", "-", Type::UInt, 50);

    m_parameters = {
        {DiagModeIndex, Type::UInt, true, QStringLiteral("diag.mode"), 0, 0, 3},
        {1, Type::UInt, true, QStringLiteral("diag.period_ms"), 20, 5, 1000}
    };
}

bool MockTransport::open(QString &error)
{
    close();
    error.clear();
    m_decoder.reset();
    m_cache.clear();
    m_values.clear();
    m_streams.clear();
    m_streams.resize(m_channels.size());
    m_qos = {};
    m_generation = m_events = 0;
    m_layoutHash = Layout;
    Writer description;
    for (auto &c : m_channels) {
        c.currentHz = 0;
        description.bytes(packChannel(c));
    }
    // A fresh mock boot intentionally exercises hash renewal on reconnect.
    m_catalogHash = crc32(description.data) ^ QRandomGenerator::global()->generate();
    for (const auto &p : std::as_const(m_parameters))
        m_values.append(p.initial);
    m_clock.start();
    m_open = true;
    return true;
}

void MockTransport::close()
{
    ++m_epoch;
    m_open = false;
    m_timer->stop();
}

bool MockTransport::write(const QByteArray &wire)
{
    if (!m_open || wire.isEmpty())
        return false;
    QTimer::singleShot(1, this, [this, wire, epoch = m_epoch] {
        if (!m_open || epoch != m_epoch)
            return;
        const qsizetype cut = std::min<qsizetype>(7, wire.size());
        receive(wire.left(cut));
        receive(wire.mid(cut));
    });
    return true;
}

void MockTransport::receive(const QByteArray &wire)
{
    const auto previous = m_decoder.stats().errors();
    const auto frames = m_decoder.feed(wire);
    m_qos.rxErrors += quint32(m_decoder.stats().errors() - previous);
    for (const auto &frame : frames) {
        ++m_qos.rxFrames;
        handle(frame);
    }
}

void MockTransport::handle(const Frame &request)
{
    const auto now = m_clock.elapsed();
    while (!m_cache.isEmpty() && m_cache.head().expires <= now)
        m_cache.dequeue();
    for (const auto &item : std::as_const(m_cache)) {
        const auto &f = item.request;
        if (f.sequence == request.sequence && f.service == request.service
            && f.message == request.message) {
            const bool same = f.kind == request.kind && f.flags == request.flags
                && f.payload == request.payload;
            send(same ? item.response : responseWire(request, Status::Conflict));
            return;
        }
    }

    Writer body;
    quint8 flags = 0;
    Status result = Status::UnsupportedService;
    if (request.kind != Kind::Request)
        result = Status::BadKind;
    else if (request.flags)
        result = Status::BadFlags;
    else if (request.service == System::Id)
        result = system(request, body);
    else if (request.service == Config::Id)
        result = config(request, body, flags);
    else if (request.service == Telemetry::Id)
        result = telemetry(request, body, flags);

    const auto reply = responseWire(request, result, body.data, flags);
    if (m_cache.size() >= 4)
        m_cache.dequeue();
    m_cache.enqueue(Cached{request, reply, now + 2000});
    if (result == Status::Ok && request.service == Config::Id && request.message == Config::Write) {
        send(responseWire(request, Status::Accepted));
        QTimer::singleShot(25, this, [this, reply, epoch = m_epoch] {
            if (m_open && epoch == m_epoch)
                send(reply);
        });
    } else {
        send(reply);
    }
}

void MockTransport::send(const QByteArray &bytes)
{
    if (!m_open || bytes.isEmpty()) {
        ++m_qos.txDrops;
        return;
    }
    ++m_qos.txFrames;
    const auto cut = bytes.size() / 2;
    emit readyRead(bytes.left(cut));
    emit readyRead(bytes.mid(cut));
}

Status MockTransport::system(const Frame &f, Writer &out)
{
    if (f.message != System::Echo && !f.payload.isEmpty())
        return Status::BadLength;
    switch (f.message) {
    case System::Hello:
        out.u8(Version).u8(0).u16(MaxPayload).u32(0x3f).u8(1).u8(4).u16(0x000f);
        break;
    case System::QosGet:
        out.u32(m_qos.rxFrames).u32(m_qos.rxErrors).u32(m_qos.txFrames).u32(m_qos.txDrops)
            .u32(m_qos.txQueueDrops).u32(m_qos.uartTxErrors).u32(m_qos.uartTxAborts)
            .u32(m_qos.txFrames);
        break;
    case System::QosReset:
        m_qos = {};
        break;
    case System::Echo:
        if (f.payload.size() > MaxPayload - 2)
            return Status::BadLength;
        out.bytes(f.payload);
        break;
    default: return Status::UnsupportedMessage;
    }
    return Status::Ok;
}

Status MockTransport::page(const Frame &f, Writer &out, quint8 &flags) const
{
    Reader r(f.payload);
    const auto cursor = r.u16();
    const auto limit = r.u8();
    if (!r.done())
        return Status::BadLength;
    const bool catalog = f.service == Telemetry::Id;
    const auto total = quint16(catalog ? m_channels.size() : m_parameters.size());
    if (!limit || cursor > total)
        return Status::InvalidArgument;

    // Small pages make all three pagination paths visible during a mock session.
    const int cap = std::min<int>(limit, catalog ? 6 : 1);
    QByteArray entries;
    quint8 count = 0;
    while (count < cap && cursor + count < total) {
        const auto at = cursor + count;
        QByteArray item;
        if (catalog) {
            item = packChannel(m_channels.at(at));
        } else if (f.message == Config::Schema) {
            item = packParameter(m_parameters.at(at));
        } else {
            const auto &p = m_parameters.at(at);
            Writer encoded;
            encoded.u16(p.index).u32(crc32(p.name.toUtf8()));
            item = encoded.data;
        }
        if (2 + 9 + entries.size() + item.size() > MaxPayload)
            break;
        entries.append(item);
        ++count;
    }
    const bool more = cursor + count < total;
    if (more && !count)
        return Status::BadLength;
    flags = more ? More : 0;
    out.u32(catalog ? m_catalogHash : m_layoutHash).u16(total)
        .u16(more ? quint16(cursor + count) : EndCursor).u8(count).bytes(entries);
    return Status::Ok;
}

Status MockTransport::config(const Frame &f, Writer &out, quint8 &flags)
{
    Reader r(f.payload);
    switch (f.message) {
    case Config::Schema:
    case Config::StableIds:
        return page(f, out, flags);
    case Config::Read: {
        const auto count = r.u8();
        if (!r.ok() || !count || count > MaxReadItems || r.left() != 2 * count)
            return Status::BadLength;
        Writer body;
        body.u32(m_layoutHash).u8(count);
        for (int i = 0; i < count; ++i) {
            const auto index = r.u16();
            if (index >= m_parameters.size())
                return Status::NotFound;
            body.item({index, m_parameters.at(index).type, m_values.at(index)});
        }
        out.bytes(body.data);
        return Status::Ok;
    }
    case Config::Write:
        return changeConfig(r, out);
    case Config::State:
        if (!r.done())
            return Status::BadLength;
        out.u8(1).u8(m_generation ? 1 : 0).u16(1).u32(Application).u32(m_generation)
            .u32(0).u32(0).u16(0).u16(0).u16(0).u16(quint16(m_parameters.size()))
            .u16(0).u16(quint16(m_parameters.size()));
        return Status::Ok;
    case Config::Identity:
        if (!r.done())
            return Status::BadLength;
        out.u8(1).u8(1).u16(0).u32(1)
            .bytes(QByteArray("SKYWALKER-MOCK-00001").leftJustified(20, char(0), true));
        return Status::Ok;
    case Config::Save:
    case Config::Load:
    default:
        return Status::UnsupportedMessage;
    }
}

Status MockTransport::changeConfig(Reader &r, Writer &out)
{
    const auto hash = r.u32();
    const auto count = r.u8();
    const auto result = [&](Status status, quint8 failed = 0xff) {
        out.u32(m_layoutHash).u8(count).u8(failed).u8(quint8(quint16(status) & 0xff)).u8(0);
        return status;
    };
    if (!r.ok() || !count)
        return result(Status::BadLength);
    if (hash != m_layoutHash)
        return Status::InvalidArgument;
    auto next = m_values;
    QSet<quint16> changed;
    for (quint8 i = 0; i < count; ++i) {
        const auto value = r.item();
        if (!r.ok())
            return result(Status::BadLength, i);
        if (value.index >= m_parameters.size())
            return result(Status::NotFound, i);
        const auto &p = m_parameters.at(value.index);
        if (!p.registered || changed.contains(value.index))
            return result(Status::InvalidArgument, i);
        if (p.type != value.type)
            return result(Status::TypeMismatch, i);
        if (value.value < p.minimum || value.value > p.maximum)
            return result(Status::OutOfRange, i);
        changed.insert(value.index);
        next[value.index] = value.value;
    }
    if (!r.done())
        return result(Status::BadLength);
    m_values.swap(next);
    ++m_generation;
    if (changed.contains(DiagModeIndex) && m_values.at(DiagModeIndex) != 3) {
        m_timer->stop();
        for (auto &c : m_channels)
            c.currentHz = 0;
    }
    return result(Status::Ok);
}

Status MockTransport::telemetry(const Frame &f, Writer &out, quint8 &flags)
{
    if (f.message == Telemetry::List)
        return page(f, out, flags);
    if (f.message != Telemetry::Subscribe && f.message != Telemetry::Cancel
        && f.message != Telemetry::CancelAll)
        return Status::UnsupportedMessage;

    Reader r(f.payload);
    const auto hash = r.u32();
    if (!r.ok())
        return Status::BadLength;
    if (hash != m_catalogHash)
        return Status::InvalidArgument;

    auto next = m_channels;
    if (f.message == Telemetry::CancelAll) {
        for (auto &c : next)
            c.currentHz = 0;
    } else {
        const auto count = r.u8();
        const bool subscribe = f.message == Telemetry::Subscribe;
        if (!r.ok() || !count || r.left() != (subscribe ? 4 : 2) * count)
            return Status::BadLength;
        QSet<quint16> used;
        for (int i = 0; i < count; ++i) {
            const auto index = r.u16();
            const quint16 rate = subscribe ? r.u16() : 0;
            if (index >= next.size())
                return Status::NotFound;
            if (used.contains(index))
                return Status::InvalidArgument;
            if (subscribe && !validRate(rate, next.at(index).maxHz))
                return Status::OutOfRange;
            used.insert(index);
            next[index].currentHz = rate;
        }
    }
    if (!r.done())
        return Status::BadLength;

    int active = 0;
    int total = 0;
    for (const auto &c : std::as_const(next)) {
        active += c.currentHz != 0;
        total += c.currentHz;
    }
    if (total > TotalRate || active > 255)
        return Status::OutOfRange;

    const auto start = nowUs();
    for (qsizetype i = 0; i < next.size(); ++i) {
        if (next.at(i).currentHz != m_channels.at(i).currentHz) {
            auto &stream = m_streams[i];
            stream.firstUs = start;
            stream.sent = 0;
        }
    }
    m_channels.swap(next);
    if (active && !m_timer->isActive())
        m_timer->start();
    else if (!active)
        m_timer->stop();
    out.u32(m_catalogHash).u8(quint8(active)).u16(quint16(total));
    return Status::Ok;
}

double MockTransport::generate(quint16 index, double t)
{
    const double wave = Tau * 0.35 * t;
    const double noise = 2.0 * m_random.generateDouble() - 1.0;
    switch (index) {
    case 0: return 0.85 * std::sin(wave);
    case 1: return 0.85 * Tau * 0.35 * std::cos(wave) + 0.018 * noise;
    case 2: return 0.32 * std::sin(wave * 1.6 + 0.4) + 0.035 * std::sin(wave * 5.0);
    case 3: return 0.67 * std::sin(wave - 0.9) + 0.007 * noise;
    case 4: return 0.9 * std::cos(wave * 0.65 - 0.2);
    case 5: return 2.5 * std::sin(wave * 0.2 + 0.75);
    case 6: return 9.81 + 0.24 * std::sin(wave * 2.5) + 0.028 * noise;
    case 7: return m_qos.rxErrors;
    case 8: return 39.5 + 1.5 * std::cos(0.13 * t) + 0.04 * noise;
    case 9: return 23.7 + 0.09 * std::sin(wave * 0.3) + 0.02 * noise;
    case 10: return 1.2 + 0.8 * std::abs(std::sin(wave)) + 0.03 * noise;
    case 11: return 28.0 + 5.0 * std::cos(wave * 0.73) + 1.5 * noise;
    case 12: return std::round(8.0 * std::sin(wave * 0.4) + 2.0 * noise);
    case 13: return 1;
    case 14: return noise;
    case 15: return std::sin(wave) >= 0 ? 1 : 0;
    case 24: return 1.4 * std::sin(wave * 0.7) + 0.05 * noise;
    case 25: return 1.8 * std::cos(wave * 1.1) + 0.02 * noise;
    case 26: return 0.9 * std::sin(wave * 1.5 + 0.3) + 0.02 * noise;
    case 27: return 520.0 + 4.0 * std::sin(wave * 0.5) + 0.8 * noise;
    case 28: return -520.0 + 4.0 * std::cos(wave * 0.5) + 0.8 * noise;
    case 29: return 12.0 * std::max(0.0, std::sin(wave * 0.8)) + 0.1 * noise;
    case 30: {
        const quint64 tick = quint64(std::max(0.0, t) * 1e6);
        const bool drive3Ok = (tick / 2'000'000) % 3 != 1;
        const bool dialOk = (tick / 2'000'000) % 4 != 2;
        quint32 packed = 0;
        for (int i = 0; i < 14; ++i) {
            const bool ok = (i != 7 || drive3Ok) && (i != 13 || dialOk);
            packed |= (ok ? 1u : 2u) << (i * 2);
        }
        return double(packed);
    }
    default: return (index < 20 ? 0.8 : 18.0) * std::sin(wave + (index % 4) * 0.4);
    }
}

void MockTransport::tick()
{
    const quint64 now = nowUs();
    QByteArray burst;
    // Absolute deadlines avoid drift for rates such as 35 Hz. Coalesce several
    // complete wire frames if the event loop woke after more than one sample.
    for (int pass = 0; pass < 8; ++pass) {
        Samples group;
        group.reserve(MaxSamples);
        for (const auto &c : std::as_const(m_channels)) {
            if (!c.currentHz)
                continue;
            auto &stream = m_streams[c.index];
            const auto due = ((now - stream.firstUs) * c.currentHz) / 1000000;
            if (stream.sent >= due)
                continue;
            if (due - stream.sent > 8) {
                const auto skip = due - stream.sent - 8;
                stream.sequence += quint32(skip);
                stream.sent += skip;
                m_qos.txDrops += quint32(skip);
            }
            if (group.size() >= MaxSamples)
                break;
            ++stream.sent;
            const quint64 sampleUs = stream.firstUs + stream.sent * 1000000 / c.currentHz;
            // In mock mode one chassis drive and one gimbal feeder occasionally report invalid feedback.
            const bool valid = (c.index != 23 || (sampleUs / 2'000'000) % 3 != 1)
                               && (c.index != 29 || (sampleUs / 2'000'000) % 4 != 2);
            group.append(Sample{c.index, c.type, valid, ++stream.sequence, sampleUs,
                                generate(c.index, double(sampleUs) / 1e6)});
        }
        if (group.isEmpty())
            break;
        const Frame frame{Kind::Event, 0, Telemetry::Id, Telemetry::Data,
                          ++m_events, packData(m_catalogHash, now, group)};
        burst.append(encodeFrame(frame));
        ++m_qos.txFrames;
    }
    if (!burst.isEmpty())
        emit readyRead(burst);
}
