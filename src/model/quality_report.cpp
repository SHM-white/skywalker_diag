#include "quality_report.h"

#include "protocol/messages.h"
#include "protocol/telemetry_quality.h"
#include "record_format.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QSaveFile>
#include <algorithm>
#include <utility>

namespace recording {
namespace {
QJsonObject qosSnapshot(const sl::Qos &qos)
{
    return {
        {"rx_frames", qint64(qos.rxFrames)}, {"rx_errors", qint64(qos.rxErrors)},
        {"tx_frames", qint64(qos.txFrames)}, {"tx_drops", qint64(qos.txDrops)},
        {"tx_queue_drops", qint64(qos.txQueueDrops)}, {"uart_tx_errors", qint64(qos.uartTxErrors)},
        {"uart_tx_aborts", qint64(qos.uartTxAborts)}, {"uart_tx_completed", qint64(qos.uartTxCompleted)},
        {"has_extended", qos.hasExtended}
    };
}

QJsonObject analyzeRaw(QFile &file)
{
    sl::FrameDecoder decoder;
    sl::EventSequenceTracker tracker;
    QJsonValue firstQos(QJsonValue::Null);
    QJsonValue lastQos(QJsonValue::Null);
    qint64 badPayloads = 0;
    qint64 validFrames = 0;
    while (!file.atEnd()) {
        const auto chunk = file.read(64 * 1024);
        if (chunk.isEmpty())
            break;
        const auto frames = decoder.feed(chunk);
        validFrames += frames.size();
        for (const auto &frame : frames) {
            if (frame.kind == sl::Kind::Event && frame.service == sl::Telemetry::Id
                && frame.message == sl::Telemetry::Data) {
                quint32 hash = 0;
                quint64 encodeUs = 0;
                sl::Samples samples;
                if (sl::readData(frame.payload, hash, encodeUs, samples))
                    tracker.observe(frame.sequence);
                else
                    ++badPayloads;
            } else if (frame.kind == sl::Kind::Response && frame.service == sl::System::Id
                       && frame.message == sl::System::QosGet && frame.payload.size() >= 18) {
                sl::Reader reader(frame.payload);
                if (sl::Status(reader.u16()) == sl::Status::Ok) {
                    lastQos = qosSnapshot(sl::readQos(reader));
                    if (firstQos.isNull())
                        firstQos = lastQos;
                }
            }
        }
    }
    const auto &stats = decoder.stats();
    return {
        {"present", true}, {"bytes", file.pos()}, {"valid_frames", validFrames},
        {"data_v2_events", qint64(tracker.events)}, {"first_event_seq", qint64(tracker.firstSeq)},
        {"last_event_seq", qint64(tracker.lastSeq)}, {"expected_event_span", qint64(tracker.expectedSpan())},
        {"missing_event_seqs", qint64(tracker.gaps)}, {"gap_ratio", tracker.gapRatio()},
        {"duplicate_events", qint64(tracker.duplicates)}, {"out_of_order_events", qint64(tracker.outOfOrder)},
        {"bad_payloads", badPayloads}, {"cobs_errors", qint64(stats.cobs)},
        {"crc_errors", qint64(stats.crc)}, {"malformed_frames", qint64(stats.malformed)},
        {"oversized_frames", qint64(stats.oversized)}, {"qos_first", firstQos}, {"qos_last", lastQos}
    };
}

struct ChannelStats {
    sl::Channel channel;
    qint64 samples = 0;
    qint64 valid = 0;
    bool rateChanged = false;
    bool prevValid = false;
    quint64 firstValidUs = 0;
    quint64 lastValidUs = 0;
    std::vector<qint64> intervals;

    void observe(const sl::Channel &c, const sl::Sample &s)
    {
        const bool changed = samples && c.currentHz != channel.currentHz;
        rateChanged |= changed;
        channel = c;
        ++samples;
        if (s.valid) {
            if (!valid)
                firstValidUs = s.sampleUs;
            if (prevValid && !changed && s.sampleUs > lastValidUs)
                intervals.push_back(qint64(s.sampleUs - lastValidUs));
            lastValidUs = s.sampleUs;
            ++valid;
        }
        prevValid = s.valid;
    }
};

void summarize(const QMap<quint16, ChannelStats> &channels, double gapFactor, QJsonObject &report)
{
    QJsonArray rows;
    QString worstChannel;
    double worstP99 = 0;
    double worstMax = 0;
    qint64 totalGaps = 0;
    for (const auto &entry : channels) {
        const auto &c = entry.channel;
        const auto stats = sl::computeIntervalStats(entry.intervals, c.currentHz, gapFactor);
        const double hz = stats.count && entry.lastValidUs > entry.firstValidUs
            ? double(stats.count) * 1e6 / double(entry.lastValidUs - entry.firstValidUs) : 0.0;
        if (stats.p99Ms > worstP99) {
            worstP99 = stats.p99Ms;
            worstChannel = c.name;
        }
        worstMax = std::max(worstMax, stats.maxMs);
        totalGaps += qint64(stats.timeGapCount);
        rows.append(QJsonObject{
            {"index", int(c.index)}, {"name", c.name}, {"unit", c.unit},
            {"subscribed_hz", int(c.currentHz)}, {"rate_changed", entry.rateChanged},
            {"samples", entry.samples}, {"valid_samples", entry.valid},
            {"invalid_samples", entry.samples - entry.valid}, {"valid_intervals", qint64(stats.count)},
            {"first_sample_us", qint64(entry.firstValidUs)}, {"last_sample_us", qint64(entry.lastValidUs)},
            {"effective_hz", hz}, {"mean_interval_ms", stats.meanMs}, {"jitter_ms", stats.jitterMs},
            {"p95_ms", stats.p95Ms}, {"p99_ms", stats.p99Ms}, {"max_interval_ms", stats.maxMs},
            {"time_gap_count", qint64(stats.timeGapCount)}
        });
    }
    report.insert("channels", rows);
    report.insert("summary", QJsonObject{
        {"channel_count", int(rows.size())}, {"worst_channel", worstChannel},
        {"worst_p99_ms", worstP99}, {"worst_max_interval_ms", worstMax}, {"total_time_gaps", totalGaps}
    });
}
} // namespace

QJsonObject analyzeRecording(const QString &dirOrCsvPath, double gapFactor)
{
    const QFileInfo input(dirOrCsvPath);
    const QDir dir = input.isDir() ? QDir(input.absoluteFilePath()) : input.absoluteDir();
    const QString csvPath = input.isDir() ? dir.filePath("telemetry.csv") : input.absoluteFilePath();
    QJsonObject report{
        {"format", QStringLiteral("skywalker.quality_report")}, {"version", 1},
        {"path", dir.absolutePath()}, {"csv_path", csvPath}, {"gap_factor", gapFactor}
    };
    if (dir.exists("metadata.json"))
        report.insert("metadata_path", dir.filePath("metadata.json"));

    QFile csv(csvPath);
    if (!csv.open(QIODevice::ReadOnly)) {
        report.insert("error", csvPath + QStringLiteral(" · ") + csv.errorString());
        return report;
    }
    if (csv.readLine().trimmed() != header()) {
        report.insert("error", QStringLiteral("CSV 表头不匹配"));
        return report;
    }
    QMap<quint16, ChannelStats> channels;
    qint64 lineNumber = 1;
    while (!csv.atEnd()) {
        const auto line = csv.readLine();
        ++lineNumber;
        sl::Sample sample;
        sl::Channel channel;
        QString error;
        if (!parseRow(line, sample, channel, error)) {
            report.insert("error", QStringLiteral("CSV 第 %1 行 · %2").arg(lineNumber).arg(error));
            return report;
        }
        channels[sample.index].observe(channel, sample);
    }
    if (csv.error() != QFileDevice::NoError) {
        report.insert("error", csv.errorString());
        return report;
    }
    summarize(channels, gapFactor, report);

    QFile raw(dir.filePath("rx.bin"));
    if (!raw.exists()) {
        report.insert("raw_rx", QJsonObject{{"present", false}});
        report.insert("csv_only_limitation", QStringLiteral(
            "仅包含 telemetry.csv，缺少原始 rx.bin，无法统计 DATA_V2 外层事件序号缺口与底层 COBS/CRC 错帧。"));
    } else if (!raw.open(QIODevice::ReadOnly)) {
        report.insert("error", raw.fileName() + QStringLiteral(" · ") + raw.errorString());
    } else {
        report.insert("raw_rx", analyzeRaw(raw));
        if (raw.error() != QFileDevice::NoError)
            report.insert("error", raw.errorString());
    }
    return report;
}

bool saveQualityReport(const QString &directory, const QJsonObject &report, QString *error)
{
    if (report.contains("error")) {
        if (error)
            *error = report.value("error").toString();
        return false;
    }
    QSaveFile file(QDir(directory).filePath("quality_report.json"));
    const auto bytes = QJsonDocument(report).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    return true;
}

bool writeQualityReport(const QString &directory, QString *error)
{
    return saveQualityReport(directory, analyzeRecording(directory), error);
}
} // namespace recording
