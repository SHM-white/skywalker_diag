#include "record_format.h"

#include <array>
#include <limits>

namespace recording {
namespace {
QByteArray quote(const QString &field)
{
    QByteArray bytes = field.toUtf8();
    if (!bytes.contains(',') && !bytes.contains('"'))
        return bytes;
    bytes.replace("\"", "\"\"");
    return '"' + bytes + '"';
}

// Input names on the wire are already restricted to a single UTF-8 line.
bool split(const QByteArray &line, std::array<QByteArray, 12> &fields)
{
    qsizetype end = line.size();
    if (end && line.at(end - 1) == '\n')
        --end;
    if (end && line.at(end - 1) == '\r')
        --end;
    qsizetype pos = 0;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (pos < end && line.at(pos) == '"') {
            ++pos;
            bool closed = false;
            while (pos < end) {
                const char c = line.at(pos++);
                if (c != '"') {
                    fields[i].append(c);
                } else if (pos < end && line.at(pos) == '"') {
                    ++pos;
                    fields[i].append('"');
                } else {
                    closed = true;
                    break;
                }
            }
            if (!closed)
                return false;
        } else {
            const auto start = pos;
            while (pos < end && line.at(pos) != ',') {
                if (line.at(pos) == '"')
                    return false;
                ++pos;
            }
            fields[i] = line.mid(start, pos - start);
        }
        if (i + 1 < fields.size() && (pos >= end || line.at(pos++) != ','))
            return false;
    }
    return pos == end;
}

template<typename T>
bool unsignedField(const QByteArray &field, T &out)
{
    if (field.isEmpty() || field.size() > 20)
        return false;
    for (const char c : field)
        if (c < '0' || c > '9')
            return false;
    bool ok = false;
    const auto n = field.toULongLong(&ok, 10);
    if (!ok || n > quint64(std::numeric_limits<T>::max()))
        return false;
    out = T(n);
    return true;
}
}

QByteArray header()
{
    return QByteArrayLiteral("host_time_us,elapsed_us,sample_time_us,sequence,index,name,unit,type,max_hz,rate_hz,valid,value");
}

QByteArray descriptor(const sl::Channel &c)
{
    return QByteArray::number(c.index) + ',' + quote(c.name) + ',' + quote(c.unit) + ','
        + sl::typeText(c.type).toLatin1() + ',' + QByteArray::number(c.maxHz) + ','
        + QByteArray::number(c.currentHz);
}

void appendRow(QByteArray &out, const sl::Sample &s, qint64 originUs,
               const QByteArray &description)
{
    out.append(QByteArray::number(s.hostUs)).append(',')
        .append(QByteArray::number(s.elapsedUs - originUs)).append(',')
        .append(QByteArray::number(s.sampleUs)).append(',')
        .append(QByteArray::number(s.sequence)).append(',')
        .append(description).append(s.valid ? ",1," : ",0,")
        .append(sl::numberText(s.type, s.value).toLatin1()).append('\n');
}

bool parseRow(const QByteArray &line, sl::Sample &s, sl::Channel &c, QString &error)
{
    std::array<QByteArray, 12> f;
    if (line.size() > MaxLineBytes || line.contains('\0') || !split(line, f)) {
        error = QStringLiteral("列数或引号格式错误");
        return false;
    }
    if (!unsignedField(f[0], s.hostUs) || !unsignedField(f[1], s.elapsedUs)
        || !unsignedField(f[2], s.sampleUs) || !unsignedField(f[3], s.sequence)
        || !unsignedField(f[4], s.index) || !unsignedField(f[8], c.maxHz)
        || !unsignedField(f[9], c.currentHz) || (c.currentHz && !sl::validRate(c.currentHz, c.maxHz))
        || s.elapsedUs > std::numeric_limits<qint64>::max() / 2) {
        error = QStringLiteral("时间、序号、索引或频率无效");
        return false;
    }
    if (f[5].isEmpty() || f[5].size() > 255 || f[6].size() > 255
        || !f[5].isValidUtf8() || !f[6].isValidUtf8() || f[5].contains('\r') || f[6].contains('\r')) {
        error = QStringLiteral("变量名称或单位无效");
        return false;
    }
    c.index = s.index;
    c.name = QString::fromUtf8(f[5]);
    c.unit = QString::fromUtf8(f[6]);
    if (f[7] == "f32")
        c.type = sl::Type::Float;
    else if (f[7] == "i32")
        c.type = sl::Type::Int;
    else if (f[7] == "u32")
        c.type = sl::Type::UInt;
    else if (f[7] == "bool")
        c.type = sl::Type::Bool;
    else {
        error = QStringLiteral("未知的变量类型");
        return false;
    }
    s.type = c.type;
    if ((f[10] != "0" && f[10] != "1") || !sl::parseNumber(QString::fromLatin1(f[11]), s.type, s.value)) {
        error = QStringLiteral("有效位或数值错误");
        return false;
    }
    s.valid = f[10] == "1";
    return true;
}
} // namespace recording
