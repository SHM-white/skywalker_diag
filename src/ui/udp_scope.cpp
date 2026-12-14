#include "udp_scope.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <cmath>

namespace {
constexpr int MaxChannels = 64;
constexpr int MaxPacket = 8192;

void flatten(const QJsonObject &object, const QString &prefix, QMap<QString, double> &out, int depth)
{
    if (depth > 5)
        return;
    for (auto it = object.constBegin(); it != object.constEnd() && out.size() < MaxChannels; ++it) {
        const auto key = prefix + it.key();
        if (key.isEmpty() || key.size() > 96 || key.contains(QChar::Null))
            continue;
        const auto value = it.value();
        if (value.isObject())
            flatten(value.toObject(), key + QLatin1Char('/'), out, depth + 1);
        else if (value.isBool())
            out.insert(key, value.toBool() ? 1.0 : 0.0);
        else if (value.isDouble() && std::isfinite(value.toDouble()) && std::abs(value.toDouble()) < 1e30)
            out.insert(key, value.toDouble());
    }
}
}

UdpScope::UdpScope(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &UdpScope::drain);
}

void UdpScope::start(int port)
{
    stop();
    if (port < 1024 || port > 65535) {
        m_status = tr("Port must be between 1024 and 65535.");
    } else if (!m_socket.bind(QHostAddress::LocalHost, quint16(port), QAbstractSocket::DontShareAddress)) {
        m_status = m_socket.errorString();
    } else {
        m_channels.clear();
        m_catalog.populate({}, {}, true);
        m_sequence = 0;
        m_clock.start();
        m_timer.start();
        m_status = tr("Listening on 127.0.0.1:%1").arg(port);
    }
    emit statusChanged();
}

void UdpScope::stop()
{
    m_timer.stop();
    m_socket.close();
    m_status = tr("Stopped");
    emit statusChanged();
}

void UdpScope::drain()
{
    // Bound both work and allocation even if a noisy local producer floods UDP.
    const qint64 elapsed = m_clock.nsecsElapsed() / 1000;
    sl::Samples batch;
    for (int i = 0; i < 16 && m_socket.hasPendingDatagrams(); ++i) {
        const auto size = m_socket.pendingDatagramSize();
        QByteArray data(qMin<qint64>(qMax<qint64>(size, 1), MaxPacket), Qt::Uninitialized);
        const auto got = m_socket.readDatagram(data.data(), data.size());
        if (got <= 0 || size > MaxPacket)
            continue;
        data.resize(got);
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject())
            continue;
        QMap<QString, double> values;
        flatten(doc.object(), {}, values, 0);
        if (m_channels.isEmpty() && !values.isEmpty()) {
            sl::Channels channels;
            for (auto it = values.cbegin(); it != values.cend(); ++it) {
                const auto index = quint16(channels.size());
                m_channels.insert(it.key(), index);
                channels.append(sl::Channel{index, sl::Type::Float, 50, 50, 2, it.key(), {}});
            }
            m_catalog.populate(channels, {}, true);
        }
        ++m_sequence;
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const auto key = m_channels.constFind(it.key());
            if (key != m_channels.cend())
                batch.append(sl::Sample{key.value(), sl::Type::Float, true, m_sequence,
                                       quint64(elapsed), it.value(), elapsed, 0});
        }
    }
    m_catalog.append(batch);
    m_catalog.advance(elapsed);
}
