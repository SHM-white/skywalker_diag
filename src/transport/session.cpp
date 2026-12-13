#include "session.h"

#include "mock_transport.h"
#ifdef SKYWALKER_SERIAL
#include "serial_transport.h"
#endif
#include <QMetaObject>
#include <algorithm>
#include <utility>

Session::Session(Recorder *recorder, QObject *parent)
    : QObject(parent), m_recorder(recorder), m_client(new sl::Client(this)),
      m_retry(new QTimer(this)), m_flush(new QTimer(this))
{
    m_retry->setSingleShot(true);
    m_flush->setInterval(25);
    m_flush->setTimerType(Qt::PreciseTimer);
    connect(m_retry, &QTimer::timeout, this, [this] {
        if (m_wanted) {
            ++m_reconnects;
            open();
        }
    });
    connect(m_flush, &QTimer::timeout, this, &Session::flush);
    connect(m_client, &sl::Client::linkFailure, this, &Session::scheduleFailure);
    connect(m_client, &sl::Client::sessionEnded, this, &Session::disconnectDevice);
    connect(m_client, &sl::Client::transmit, this, [this](const QByteArray &wire) {
        if (!m_transport || !m_transport->write(wire))
            scheduleFailure(QStringLiteral("传输写入失败"));
    });
    connect(m_client, &sl::Client::catalogReady, this,
            [this](quint32 hash, const sl::Channels &channels) {
        m_hash = hash;
        m_channels = channels;
    });
    connect(m_client, &sl::Client::identityReady, this, [this](const sl::Identity &id) {
        m_serial = id.valid ? QString::fromLatin1(id.serial.toHex()) : QString();
    });
    connect(m_client, &sl::Client::samplesReceived, this, [this](const sl::Samples &samples) {
        if (m_recording)
            m_chunk.samples.append(samples);
        m_display.append(samples);
        if (m_display.size() > 16384) {
            m_displayDrops += quint64(m_display.size() - 8192);
            m_display.remove(0, m_display.size() - 8192);
        }
    });
    connect(m_client, &sl::Client::ratesDone, this,
            [this](const sl::Rates &rates, bool, const QString &) {
        for (auto &c : m_channels)
            c.currentHz = rates.value(c.index);
        if (m_recording) {
            flushRecording();
            const qint64 at = m_client->elapsedUs() - m_originUs;
            QMetaObject::invokeMethod(m_recorder, [worker = m_recorder, rates, at] {
                worker->ratesChanged(at, rates);
            }, Qt::QueuedConnection);
        }
    });

    connect(m_recorder, &Recorder::progress, this, &Session::recordProgress, Qt::QueuedConnection);
    connect(m_recorder, &Recorder::consumed, this, [this] {
        if (m_backlog > 0)
            --m_backlog;
    }, Qt::QueuedConnection);
    connect(m_recorder, &Recorder::finished, this,
            [this](const QString &dir, const QString &message, bool error) {
        m_recording = m_recordPending = false;
        m_chunk = {};
        emit recordFinished(dir, message, error);
    }, Qt::QueuedConnection);
}

void Session::enumerate()
{
#ifdef SKYWALKER_SERIAL
    emit portsReady(SerialTransport::ports());
#else
    emit portsReady({});
#endif
}

void Session::connectDevice(bool simulated, const QString &port, int baud)
{
    release();
    m_mock = simulated;
    m_port = port;
    m_baud = baud;
    m_wanted = true;
    m_reconnects = 0;
    open();
}

void Session::disconnectDevice()
{
    m_wanted = false;
    release();
    emit reset(++m_epoch, QStringLiteral("idle"), QStringLiteral("未连接"), m_reconnects);
}

void Session::release()
{
    m_retry->stop();
    m_flush->stop();
    if (m_recording)
        stopRecording(QStringLiteral("会话结束，已停止录制"));
    m_client->stop();
    if (m_transport) {
        disconnect(m_transport, nullptr, this, nullptr);
        m_transport->close();
        m_transport->deleteLater();
        m_transport = nullptr;
    }
    m_display.clear();
    m_inFlight = false;
    m_displayDrops = 0;
    m_lastStats = 0;
    m_channels.clear();
    m_serial.clear();
    m_hash = 0;
}

void Session::open()
{
    emit reset(++m_epoch, QStringLiteral("opening"), QStringLiteral("正在握手并拉取目录"), m_reconnects);
    if (m_mock) {
        m_transport = new MockTransport(this);
    } else {
#ifdef SKYWALKER_SERIAL
        m_transport = new SerialTransport(m_port, m_baud, this);
#else
        m_wanted = false;
        emit reset(++m_epoch, QStringLiteral("idle"), QStringLiteral("当前平台未启用桌面串口"), m_reconnects);
        return;
#endif
    }
    connect(m_transport, &Transport::failed, this, &Session::scheduleFailure);
    connect(m_transport, &Transport::readyRead, this, [this](const QByteArray &bytes) {
        if (m_recording)
            m_chunk.raw.append(bytes);
        m_client->receive(bytes);
        if (m_recording && m_chunk.raw.size() >= 64 * 1024)
            flushRecording();
    });
    QString error;
    if (!m_transport->open(error)) {
        failure(error);
        return;
    }
    const auto startClient = [this, epoch = m_epoch] {
        if (m_wanted && epoch == m_epoch) {
            m_flush->start();
            m_client->start();
        }
    };
    if (m_mock) {
        startClient();
    } else {
        // Give USB-UART bridges (CH340 / DAPLink) a brief settle window after
        // opening the port, then send a single newline-prefixed mode command
        // (the leading newline flushes any partial ASCII line left by a prior
        // binary frame) before starting SirinLink HELLO.
        const auto epoch = m_epoch;
        QTimer::singleShot(40, Qt::PreciseTimer, this, [this, epoch] {
            if (m_wanted && epoch == m_epoch && m_transport) {
                if (!m_transport->write(QByteArrayLiteral("\nmode=sirinlink\n")))
                    failure(QStringLiteral("SirinLink 引导命令发送失败"));
            }
        });
        QTimer::singleShot(110, Qt::PreciseTimer, this, startClient);
    }
}

void Session::scheduleFailure(const QString &reason)
{
    const auto epoch = m_epoch;
    QTimer::singleShot(0, this, [this, reason, epoch] {
        if (m_wanted && epoch == m_epoch)
            failure(reason);
    });
}

void Session::failure(const QString &reason)
{
    if (m_recording)
        stopRecording(QStringLiteral("连接中断，已停止录制 · ") + reason, true);
    release();
    if (!m_wanted)
        return;
    const int delay = std::min(8, 1 << std::min(m_reconnects, 3));
    emit reset(++m_epoch, QStringLiteral("retry"),
               QStringLiteral("%1 · %2 秒后重连").arg(reason).arg(delay), m_reconnects);
    m_retry->start(delay * 1000);
}

void Session::acknowledge(quint64 epoch)
{
    if (epoch == m_epoch)
        m_inFlight = false;
}

void Session::flush()
{
    if (m_recording)
        flushRecording();
    const auto time = m_client->elapsedUs();
    if (!m_inFlight && m_client->ready()) {
        m_inFlight = true;
        sl::Samples batch;
        batch.swap(m_display);
        emit samplesReady(m_epoch, batch, time);
    }
    if (time - m_lastStats >= 250'000) {
        m_lastStats = time;
        emit statsReady(m_client->stats(), m_displayDrops);
    }
}

void Session::beginRecording(quint64 epoch, const recording::Options &options)
{
    if (m_recordPending)
        return;
    if (!current(epoch)) {
        emit recordFinished({}, QStringLiteral("会话已改变，请重新开始录制"), true);
        return;
    }
    m_originUs = m_client->elapsedUs();
    recording::Info info;
    info.options = options;
    info.source = m_mock ? QStringLiteral("mock") : QStringLiteral("serial");
    info.port = m_mock ? QString() : m_port;
    info.baud = m_mock ? 0 : m_baud;
    info.serial = m_serial;
    info.catalogHash = m_hash;
    info.channels = m_channels;
    info.originUs = m_originUs;
    info.hostStartUs = m_client->hostStartUs() + m_originUs;
    m_chunk = {};
    m_recordPending = m_recording = true;
    QMetaObject::invokeMethod(m_recorder, [worker = m_recorder, info] {
        worker->begin(info);
    }, Qt::QueuedConnection);
}

void Session::flushRecording()
{
    if (m_backlog >= 120) {
        m_chunk = {};
        m_recording = false;
        QMetaObject::invokeMethod(m_recorder, [worker = m_recorder] {
            worker->finish(QStringLiteral("磁盘写入积压，录制已在最后一个完整批次停止"), true);
        }, Qt::QueuedConnection);
        return;
    }
    ++m_backlog;
    m_chunk.durationUs = m_client->elapsedUs() - m_originUs;
    auto batch = std::exchange(m_chunk, recording::Chunk{});
    QMetaObject::invokeMethod(m_recorder, [worker = m_recorder, batch = std::move(batch)] {
        worker->append(batch);
    }, Qt::QueuedConnection);
}

void Session::stopRecording(const QString &reason, bool error)
{
    if (!m_recording)
        return;
    flushRecording();
    m_recording = false;
    QMetaObject::invokeMethod(m_recorder, [worker = m_recorder, reason, error] {
        worker->finish(reason, error);
    }, Qt::QueuedConnection);
}
