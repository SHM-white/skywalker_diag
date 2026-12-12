#include "messages.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace sl {
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559,
              "SirinLink requires IEEE 754 binary32");

QString statusText(Status status)
{
    switch (status) {
    case Status::Ok: return QStringLiteral("成功");
    case Status::Accepted: return QStringLiteral("处理中");
    case Status::BadLength: return QStringLiteral("长度错误");
    case Status::BadKind: return QStringLiteral("帧类型错误");
    case Status::BadFlags: return QStringLiteral("标志错误");
    case Status::UnsupportedService: return QStringLiteral("服务不受支持");
    case Status::UnsupportedMessage: return QStringLiteral("消息不受支持");
    case Status::Busy: return QStringLiteral("设备忙");
    case Status::Conflict: return QStringLiteral("目录或配置冲突");
    case Status::InvalidArgument: return QStringLiteral("参数无效");
    case Status::NotFound: return QStringLiteral("找不到条目");
    case Status::TypeMismatch: return QStringLiteral("数据类型不符");
    case Status::OutOfRange: return QStringLiteral("数值超出范围");
    case Status::StorageError: return QStringLiteral("存储错误");
    case Status::CalibrationError: return QStringLiteral("校准错误");
    case Status::InternalError: return QStringLiteral("设备内部错误");
    }
    return QStringLiteral("未知状态");
}

QString typeText(Type type)
{
    switch (type) {
    case Type::Float: return QStringLiteral("f32");
    case Type::Int: return QStringLiteral("i32");
    case Type::UInt: return QStringLiteral("u32");
    case Type::Bool: return QStringLiteral("bool");
    }
    return {};
}

QString hex32(quint32 value)
{
    return QStringLiteral("0x%1").arg(value, 8, 16, QLatin1Char('0'));
}

quint8 valueSize(Type type)
{
    switch (type) {
    case Type::Float:
    case Type::Int:
    case Type::UInt: return 4;
    case Type::Bool: return 1;
    }
    return 0;
}

QString numberText(Type type, double value)
{
    if (type == Type::Float)
        return QString::number(value, 'g', std::numeric_limits<float>::max_digits10);
    return QString::number(qint64(value));
}

bool parseNumber(const QString &text, Type type, double &out)
{
    const QString s = text.trimmed();
    bool ok = false;
    switch (type) {
    case Type::Float: out = s.toFloat(&ok); break;
    case Type::Int: out = s.toInt(&ok, 10); break;
    case Type::UInt: out = s.toUInt(&ok, 10); break;
    case Type::Bool:
        ok = s == QStringLiteral("0") || s == QStringLiteral("1");
        out = s == QStringLiteral("1") ? 1.0 : 0.0;
        break;
    }
    return ok && std::isfinite(out);
}

bool validRate(int rate, int maximum)
{
    return rate >= 5 && rate <= MaxRate && rate <= maximum && rate % 5 == 0;
}

Writer &Writer::number(Type type, double value)
{
    switch (type) {
    case Type::Float: {
        const float f = float(value);
        quint32 bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        return u32(bits);
    }
    case Type::Int: return u32(quint32(qint32(value)));
    case Type::UInt: return u32(quint32(value));
    case Type::Bool: return u8(value != 0.0);
    }
    return *this;
}

Writer &Writer::item(const Value &value)
{
    return u16(value.index).u8(quint8(value.type)).u8(valueSize(value.type))
        .number(value.type, value.value);
}

quint8 Reader::u8()
{
    require(left() > 0);
    return ok() ? quint8(m_input[m_pos++]) : 0;
}

QByteArray Reader::bytes(qsizetype length)
{
    require(length >= 0 && length <= left());
    if (!ok())
        return {};
    const QByteArray value(m_input.data() + m_pos, length);
    m_pos += length;
    return value;
}

QString Reader::text(quint8 length)
{
    const QByteArray data = bytes(length);
    require(data.isValidUtf8() && !data.contains('\0') && !data.contains('\r') && !data.contains('\n'));
    return QString::fromUtf8(data);
}

double Reader::number(Type type)
{
    switch (type) {
    case Type::Float: {
        const quint32 bits = u32();
        float f = 0;
        std::memcpy(&f, &bits, sizeof(f));
        return double(f);
    }
    case Type::Int: {
        const quint32 bits = u32();
        qint32 signedValue = 0;
        std::memcpy(&signedValue, &bits, sizeof(bits));
        return double(signedValue);
    }
    case Type::UInt: return double(u32());
    case Type::Bool: {
        const auto flag = u8();
        require(flag <= 1);
        return flag;
    }
    }
    require(false);
    return 0;
}

Value Reader::item()
{
    Value v;
    v.index = u16();
    v.type = Type(u8());
    const auto size = u8();
    require(size != 0 && size == valueSize(v.type));
    v.value = number(v.type);
    require(std::isfinite(v.value));
    return v;
}

QByteArray packChannel(const Channel &c)
{
    const auto name = c.name.toUtf8();
    const auto unit = c.unit.toUtf8();
    Writer w;
    w.u16(c.index).u8(quint8(c.type)).u8(valueSize(c.type)).u16(c.maxHz).u16(c.currentHz)
        .u8(c.subscriptionVersion).u8(quint8(name.size())).u8(quint8(unit.size()))
        .bytes(name).bytes(unit);
    return w.data;
}

Channel readChannel(Reader &r)
{
    Channel c;
    c.index = r.u16();
    c.type = Type(r.u8());
    const auto size = r.u8();
    c.maxHz = r.u16();
    c.currentHz = r.u16();
    c.subscriptionVersion = r.u8();
    const auto nameSize = r.u8();
    const auto unitSize = r.u8();
    c.name = r.text(nameSize);
    c.unit = r.text(unitSize);
    r.require(size && size == valueSize(c.type) && !c.name.isEmpty()
              && (!c.currentHz || validRate(c.currentHz, c.maxHz)));
    return c;
}

QByteArray packParameter(const Parameter &p)
{
    const auto name = p.name.toUtf8();
    Writer w;
    w.u16(p.index).u8(quint8(p.type)).u8(p.registered).u8(valueSize(p.type))
        .u8(quint8(name.size())).bytes(name)
        .number(p.type, p.initial).number(p.type, p.minimum).number(p.type, p.maximum);
    return w.data;
}

Parameter readParameter(Reader &r)
{
    Parameter p;
    p.index = r.u16();
    p.type = Type(r.u8());
    const auto registered = r.u8();
    p.registered = registered != 0;
    const auto size = r.u8();
    const auto nameSize = r.u8();
    p.name = r.text(nameSize);
    p.initial = r.number(p.type);
    p.minimum = r.number(p.type);
    p.maximum = r.number(p.type);
    r.require(size && size == valueSize(p.type) && registered <= 1 && !p.name.isEmpty()
              && std::isfinite(p.initial) && std::isfinite(p.minimum) && std::isfinite(p.maximum)
              && p.minimum <= p.initial && p.initial <= p.maximum);
    return p;
}

QByteArray packData(quint32 hash, quint64 encodeUs, const Samples &samples)
{
    if (samples.size() > MaxSamples)
        return {};
    Writer w;
    w.u32(hash).u64(encodeUs).u8(quint8(samples.size())).u8(0).u16(0);
    for (const auto &s : samples)
        w.u16(s.index).u8(quint8(s.type)).u8(s.valid).u32(s.sequence).u64(s.sampleUs)
            .number(s.type, s.value);
    return w.data;
}

bool readData(QByteArrayView payload, quint32 &hash, quint64 &encodeUs, Samples &samples)
{
    if (payload.size() < 16 || payload.size() > 336)
        return false;
    Reader r(payload);
    hash = r.u32();
    encodeUs = r.u64();
    const quint8 count = r.u8();
    if (count > MaxSamples || r.u8() != 0 || r.u16() != 0)
        return false;
    Samples result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        Sample s;
        s.index = r.u16();
        s.type = Type(r.u8());
        const auto valid = r.u8();
        s.valid = valid != 0;
        s.sequence = r.u32();
        s.sampleUs = r.u64();
        s.value = r.number(s.type);
        if (!r.ok() || valid > 1 || !std::isfinite(s.value))
            return false;
        result.append(s);
    }
    if (!r.done())
        return false;
    samples = std::move(result);
    return true;
}
} // namespace sl
