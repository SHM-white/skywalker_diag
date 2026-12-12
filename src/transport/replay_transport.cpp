#include "replay_transport.h"

#include "model/record_format.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr qint64 HistoryUs = 60'000'000;
constexpr int PlaybackTickMs = 16;
}

ReplayTransport::ReplayTransport(QObject *parent)
    : Transport(parent), m_file(new QFile(this)), m_timer(new QTimer(this))
{
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &ReplayTransport::work);
}

void ReplayTransport::load(const QString &fileName)
{
    close();
    m_file->setFileName(fileName);
    QString error;
    if (!open(error))
        abortRead(error);
}

bool ReplayTransport::open(QString &error)
{
    if (!m_file->open(QIODevice::ReadOnly)) {
        error = m_file->errorString();
        return false;
    }
    m_fileSize = m_file->size();
    QByteArray header = m_file->readLine(recording::MaxLineBytes + 1);
    if (header.startsWith(QByteArray::fromHex("efbbbf")))
        header.remove(0, 3);
    if (header.trimmed() != recording::header()) {
        error = QStringLiteral("CSV 表头不匹配，请选择本程序录制的 telemetry.csv");
        m_file->close();
        return false;
    }
    m_line = 1;
    m_phase = Phase::Indexing;
    emit progress(0);
    m_timer->start(0);
    return true;
}

void ReplayTransport::close()
{
    m_timer->stop();
    m_file->close();
    m_phase = Phase::Closed;
    m_channels.clear();
    m_names.clear();
    m_previous.clear();
    m_index.clear();
    m_playing = m_lookahead = false;
    m_position = m_duration = m_target = m_base = 0;
    m_lastElapsed = -1;
    m_progress = -1;
    emit cleared();
}

void ReplayTransport::abortRead(const QString &reason)
{
    close();
    emit failed(reason);
}

bool ReplayTransport::next(sl::Sample &sample, sl::Channel &channel)
{
    const auto line = m_file->readLine(recording::MaxLineBytes + 1);
    QString error;
    ++m_line;
    if (line.isEmpty() || m_file->error() != QFileDevice::NoError) {
        abortRead(QStringLiteral("读取 CSV 失败 · ") + m_file->errorString());
        return false;
    }
    if (!recording::parseRow(line, sample, channel, error) || sample.elapsedUs < m_lastElapsed) {
        if (error.isEmpty())
            error = QStringLiteral("elapsed_us 时间倒退");
        abortRead(m_phase == Phase::Indexing
            ? QStringLiteral("CSV 第 %1 行 · %2").arg(m_line).arg(error)
            : QStringLiteral("回放读取失败 · ") + error);
        return false;
    }
    m_lastElapsed = sample.elapsedUs;
    return true;
}

void ReplayTransport::scan()
{
    QElapsedTimer budget;
    budget.start();
    while (!m_file->atEnd()) {
        const auto offset = m_file->pos();
        sl::Sample sample;
        sl::Channel channel;
        if (!next(sample, channel))
            return;
        const auto existing = m_channels.constFind(channel.index);
        if (existing == m_channels.cend()) {
            if (m_names.contains(channel.name)) {
                abortRead(QStringLiteral("CSV 第 %1 行 · 同名变量的索引发生变化").arg(m_line));
                return;
            }
            m_names.insert(channel.name, channel.index);
            m_channels.insert(channel.index, channel);
        } else if (existing->name != channel.name || existing->type != channel.type
                   || existing->unit != channel.unit || existing->maxHz != channel.maxHz) {
            abortRead(QStringLiteral("CSV 第 %1 行 · 同一索引的变量定义不一致").arg(m_line));
            return;
        } else if (channel.currentHz > existing->currentHz) {
            m_channels[channel.index].currentHz = channel.currentHz;
        }

        // Keep only one historical sample per channel at a checkpoint, even
        // for long recordings. Raw samples are fetched from disk on demand.
        const auto stride = std::max<qint64>(5'000'000, m_previous.size() * 20'000LL);
        if (m_index.isEmpty() || sample.elapsedUs - m_index.constLast().timeUs >= stride)
            m_index.append(Checkpoint{sample.elapsedUs, offset, m_previous.values()});
        m_previous.insert(sample.index, sample);
        m_duration = sample.elapsedUs;
        if (budget.elapsed() >= 8) {
            const int percent = int(100.0 * double(m_file->pos()) / double(m_fileSize));
            if (m_progress != percent) {
                m_progress = percent;
                emit progress(percent);
            }
            return;
        }
    }

    if (m_index.isEmpty() || m_file->error() != QFileDevice::NoError) {
        abortRead(QStringLiteral("文件没有样本或读取未完成"));
        return;
    }
    if (m_file->size() != m_fileSize) {
        abortRead(QStringLiteral("录制文件还在变化，请停止录制后重新打开"));
        return;
    }
    m_previous.clear();
    m_phase = Phase::Ready;
    emit progress(100);
    emit indexed(m_channels.values(), m_duration);
    seek(0);
}

void ReplayTransport::publish()
{
    emit positionChanged(m_position, m_playing, m_phase == Phase::Seeking);
}

void ReplayTransport::restartClock()
{
    m_base = m_position;
    m_clock.start();
}

void ReplayTransport::seek(qint64 positionUs)
{
    if (m_index.isEmpty() || m_phase == Phase::Indexing)
        return;
    if (m_file->size() != m_fileSize) {
        abortRead(QStringLiteral("文件已改变，请重新打开"));
        return;
    }
    m_target = std::clamp(positionUs, qint64(0), m_duration);
    const auto left = std::max<qint64>(0, m_target - HistoryUs);
    auto it = std::upper_bound(m_index.cbegin(), m_index.cend(), left,
        [](qint64 time, const Checkpoint &cp) { return time < cp.timeUs; });
    if (it != m_index.cbegin())
        --it;
    if (!m_file->seek(it->offset)) {
        abortRead(m_file->errorString());
        return;
    }
    m_lastElapsed = -1;
    m_lookahead = false;
    m_phase = Phase::Seeking;
    m_position = m_target;
    emit resetSamples();
    publish();
    if (!it->previous.isEmpty())
        emit samplesReady(it->previous);
    m_timer->start(0);
}

void ReplayTransport::setPlaying(bool playing)
{
    if (m_phase == Phase::Closed || m_phase == Phase::Indexing)
        return;
    m_playing = playing;
    if (playing && m_position >= m_duration) {
        seek(0);
        return;
    }
    if (m_phase == Phase::Ready) {
        if (playing) {
            restartClock();
            m_timer->start(PlaybackTickMs);
        } else {
            m_timer->stop();
        }
    }
    publish();
}

void ReplayTransport::setSpeed(double factor)
{
    if (!std::isfinite(factor) || factor < 0.25 || factor > 4.0)
        return;
    m_speed = factor;
    if (m_playing && m_phase == Phase::Ready)
        restartClock();
}

void ReplayTransport::work()
{
    switch (m_phase) {
    case Phase::Indexing: scan(); break;
    case Phase::Seeking: consume(m_target); break;
    case Phase::Ready:
        if (m_playing) {
            const auto elapsed = qint64(double(m_clock.nsecsElapsed()) / 1000.0 * m_speed);
            consume(std::min(m_duration, m_base + elapsed));
        }
        break;
    case Phase::Closed: break;
    }
}

void ReplayTransport::consume(qint64 target)
{
    QElapsedTimer budget;
    budget.start();
    sl::Samples batch;
    bool more = false;
    while (m_lookahead || !m_file->atEnd()) {
        if (!m_lookahead) {
            sl::Channel channel;
            if (!next(m_next, channel))
                return;
            m_lookahead = true;
        }
        if (m_next.elapsedUs > target)
            break;
        batch.append(m_next);
        m_lookahead = false;
        if (batch.size() >= 4096 || budget.elapsed() >= 8) {
            more = true;
            break;
        }
    }
    if (!batch.isEmpty())
        emit samplesReady(batch);
    if (more) {
        if (m_phase == Phase::Ready) {
            m_position = batch.constLast().elapsedUs;
            publish();
        }
        m_timer->start(0);
        return;
    }

    const bool wasSeeking = m_phase == Phase::Seeking;
    m_phase = Phase::Ready;
    m_position = target;
    if (m_position >= m_duration)
        m_playing = false;
    if (m_playing) {
        if (wasSeeking)
            restartClock();
        if (m_timer->interval() != PlaybackTickMs)
            m_timer->start(PlaybackTickMs);
    } else {
        m_timer->stop();
    }
    publish();
}
