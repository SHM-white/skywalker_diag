#include "recorder.h"

#include "quality_report.h"
#include "record_format.h"
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimeZone>
#include <QUuid>
#include <utility>

namespace {
bool writeBytes(QFileDevice &file, const QByteArray &bytes, qint64 &written)
{
    qint64 offset = 0;
    while (offset < bytes.size()) {
        const auto n = file.write(bytes.constData() + offset, bytes.size() - offset);
        if (n <= 0)
            return false;
        offset += n;
        written += n;
    }
    return true;
}
}

Recorder::Recorder(QObject *parent)
    : QObject(parent), m_csv(this), m_bin(this)
{
}

QString Recorder::path(const QString &name) const
{
    return QDir(m_directory).filePath(name);
}

void Recorder::begin(const recording::Info &info)
{
    if (m_running)
        return;
    m_info = info;
    m_duration = m_rows = m_csvBytes = m_rawBytes = m_lastPublish = m_lastFlush = 0;
    m_descriptions.clear();
    m_history = QJsonArray();
    m_directory.clear();

    const QString subdir = QStringLiteral("SL2_")
        + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))
        + QStringLiteral("Z_") + QUuid::createUuid().toString(QUuid::Id128).left(8);
    QDir base(info.options.directory);
    if (info.options.directory.isEmpty() || !base.mkpath(QStringLiteral(".")) || !base.mkdir(subdir)) {
        emit finished({}, QStringLiteral("无法创建录制目录，请检查路径和写入权限"), true);
        return;
    }
    m_directory = base.absoluteFilePath(subdir);
    m_csv.setFileName(path(QStringLiteral("telemetry.csv")));
    m_bin.setFileName(path(QStringLiteral("rx.bin")));
    if (!m_csv.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || !m_bin.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        const auto reason = !m_csv.isOpen() ? m_csv.errorString() : m_bin.errorString();
        m_csv.close();
        m_bin.close();
        emit finished(m_directory, QStringLiteral("创建录制文件失败 · ") + reason, true);
        return;
    }

    sl::Rates rates;
    for (const auto &c : info.channels)
        if (c.currentHz)
            rates.insert(c.index, c.currentHz);
    storeRates(0, rates);
    m_running = true;
    if (!writeBytes(m_csv, recording::header() + '\n', m_csvBytes)
        || !m_csv.flush() || !metadata(QStringLiteral("recording"), {})) {
        finish(QStringLiteral("无法写入 CSV 表头或元数据"), true);
        return;
    }
    publish();
}

void Recorder::storeRates(qint64 elapsedUs, const sl::Rates &rates)
{
    QJsonObject active;
    for (auto c : std::as_const(m_info.channels)) {
        c.currentHz = rates.value(c.index);
        m_descriptions.insert(c.index, recording::descriptor(c));
        if (c.currentHz)
            active.insert(c.name, int(c.currentHz));
    }
    m_history.append(QJsonObject{{"elapsed_us", elapsedUs}, {"rates_hz", active}});
}

void Recorder::ratesChanged(qint64 elapsedUs, const sl::Rates &rates)
{
    if (m_running)
        storeRates(elapsedUs, rates);
}

bool Recorder::metadata(const QString &state, const QString &reason)
{
    QJsonArray catalog;
    for (const auto &c : std::as_const(m_info.channels)) {
        catalog.append(QJsonObject{
            {"index", int(c.index)}, {"name", c.name}, {"unit", c.unit},
            {"type", sl::typeText(c.type)}, {"max_hz", int(c.maxHz)},
            {"subscription_version", int(c.subscriptionVersion)}
        });
    }
    const QJsonObject document{
        {"format", QStringLiteral("skywalker.telemetry")}, {"version", 1},
        {"protocol", QStringLiteral("SirinLink V2")}, {"state", state}, {"reason", reason},
        {"source", m_info.source}, {"port", m_info.port}, {"baud", m_info.baud},
        {"identity", m_info.serial}, {"catalog_hash", sl::hex32(m_info.catalogHash)},
        {"start_utc", QDateTime::fromMSecsSinceEpoch(m_info.hostStartUs / 1000,
                                                    QTimeZone::UTC).toString(Qt::ISODateWithMs)},
        {"start_host_us", m_info.hostStartUs}, {"duration_us", m_duration},
        {"csv", QStringLiteral("telemetry.csv")}, {"raw_rx", QStringLiteral("rx.bin")},
        {"quality_report", QStringLiteral("quality_report.json")},
        {"rows", m_rows}, {"csv_bytes", m_csvBytes}, {"rx_bytes", m_rawBytes},
        {"channels", catalog}, {"subscriptions", m_history}
    };
    QSaveFile file(path(QStringLiteral("metadata.json")));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const auto bytes = QJsonDocument(document).toJson(QJsonDocument::Indented);
    return file.write(bytes) == bytes.size() && file.commit();
}

void Recorder::publish()
{
    m_lastPublish = m_duration;
    emit progress(m_directory, m_duration / 1000, m_rows, m_csvBytes + m_rawBytes);
}

void Recorder::append(const recording::Chunk &batch)
{
    emit consumed();
    if (!m_running)
        return;
    QByteArray csv;
    csv.reserve(batch.samples.size() * 96);
    for (const auto &s : batch.samples) {
        const auto it = m_descriptions.constFind(s.index);
        if (it == m_descriptions.cend() || s.elapsedUs < m_info.originUs) {
            finish(QStringLiteral("录制期间目录或时间基准发生变化"), true);
            return;
        }
        recording::appendRow(csv, s, m_info.originUs, it.value());
    }
    const auto &limits = m_info.options;
    if ((limits.maxBytes && m_csvBytes + m_rawBytes + csv.size() + batch.raw.size() > limits.maxBytes)
        || (limits.maxMs && batch.durationUs > limits.maxMs * 1000)) {
        finish(QStringLiteral("已达到录制上限"));
        return;
    }
    if (!writeBytes(m_bin, batch.raw, m_rawBytes) || !writeBytes(m_csv, csv, m_csvBytes)) {
        const auto error = m_bin.error() != QFileDevice::NoError ? m_bin.errorString() : m_csv.errorString();
        finish(QStringLiteral("写入失败 · ") + error, true);
        return;
    }
    m_rows += batch.samples.size();
    m_duration = batch.durationUs;
    if (m_duration - m_lastFlush >= 1'000'000) {
        if (!m_bin.flush() || !m_csv.flush()) {
            finish(QStringLiteral("刷新录制文件失败，请检查磁盘空间"), true);
            return;
        }
        m_lastFlush = m_duration;
    }
    if (m_duration - m_lastPublish >= 250'000)
        publish();
}

void Recorder::finish(const QString &reason, bool error)
{
    if (!m_running)
        return;
    m_running = false;
    QString message = reason;
    const bool rawOk = m_bin.flush();
    const bool csvOk = m_csv.flush();
    m_bin.close();
    m_csv.close();
    if (!rawOk || !csvOk || m_bin.error() != QFileDevice::NoError || m_csv.error() != QFileDevice::NoError) {
        message += QStringLiteral(" · 文件可能未写完整");
        error = true;
    }
    QString reportError;
    if (!recording::writeQualityReport(m_directory, &reportError))
        message += QStringLiteral(" · 质量报告生成失败 · ") + reportError;
    if (!metadata(error ? QStringLiteral("error") : QStringLiteral("closed"), message)) {
        message += QStringLiteral(" · 元数据保存失败");
        error = true;
    }
    publish();
    emit finished(m_directory, message, error);
}
