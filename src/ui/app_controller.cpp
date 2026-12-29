#include "app_controller.h"
#include "mcp/mcp_server.h"
#include "model/quality_report.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMetaObject>
#include <QSet>
#include <QStandardPaths>
#include <QTime>
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
AppController::McpStartupOptions startupMcp;
const QString Example = QStringLiteral(":/configs/example_view.json");

QVariantMap qualitySummary(const QJsonObject &report, const QString &reportPath = {})
{
    const auto raw = report.value("raw_rx").toObject();
    const auto summary = report.value("summary").toObject();
    return {
        {"rxBinPresent", raw.value("present").toBool()},
        {"csvOnlyLimitation", report.value("csv_only_limitation").toString()},
        {"dataV2Events", raw.value("data_v2_events").toInteger()},
        {"missingEventSeqs", raw.value("missing_event_seqs").toInteger()},
        {"gapRatio", raw.value("gap_ratio").toDouble()},
        {"cobsErrors", raw.value("cobs_errors").toInteger()},
        {"crcErrors", raw.value("crc_errors").toInteger()},
        {"malformedFrames", raw.value("malformed_frames").toInteger()},
        {"badPayloads", raw.value("bad_payloads").toInteger()},
        {"worstChannel", summary.value("worst_channel").toString()},
        {"worstP99Ms", summary.value("worst_p99_ms").toDouble()},
        {"worstMaxMs", summary.value("worst_max_interval_ms").toDouble()},
        {"totalTimeGaps", summary.value("total_time_gaps").toInteger()},
        {"reportPath", reportPath}
    };
}

QString serialText(const sl::Identity &id)
{
    if (!id.valid)
        return QStringLiteral("未设置");
    auto text = id.serial;
    while (text.endsWith(char(0)))
        text.chop(1);
    if (!text.isEmpty() && std::all_of(text.cbegin(), text.cend(),
        [](char c) { return c >= 32 && c <= 126; }))
        return QString::fromLatin1(text);
    return QString::fromLatin1(id.serial.toHex().toUpper());
}

QString filePath(const QUrl &url)
{
#ifdef Q_OS_ANDROID
    // The system document picker grants access to this URI through Qt's file engine.
    if (url.scheme() == QStringLiteral("content"))
        return url.toString(QUrl::FullyEncoded);
#endif
    return url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()) : QString();
}

constexpr int MaxUdpChannels = 64;
constexpr int MaxUdpPacket = 8192;

void flattenUdpJson(const QJsonObject &object, const QString &prefix,
                    QMap<QString, double> &out, int depth)
{
    if (depth > 5)
        return;
    for (auto it = object.constBegin(); it != object.constEnd() && out.size() < MaxUdpChannels; ++it) {
        const auto key = prefix + it.key();
        if (key.isEmpty() || key.size() > 96 || key.contains(QChar::Null))
            continue;
        const auto value = it.value();
        if (value.isObject())
            flattenUdpJson(value.toObject(), key + QLatin1Char('/'), out, depth + 1);
        else if (value.isBool())
            out.insert(key, value.toBool() ? 1.0 : 0.0);
        else if (value.isDouble() && std::isfinite(value.toDouble()) && std::abs(value.toDouble()) < 1e30)
            out.insert(key, value.toDouble());
    }
}
}

void AppController::setStartupMcpOptions(const McpStartupOptions &options)
{
    startupMcp = options;
}

AppController::AppController(QObject *parent)
    : QObject(parent), m_recorder(new Recorder), m_session(new Session(m_recorder)),
      m_player(new ReplayTransport), m_catalog(new CatalogModel(this)),
      m_replayCatalog(new CatalogModel(this)), m_parameters(new ParameterModel(this)),
      m_saveTimer(new QTimer(this))
{
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(450);
    connect(m_saveTimer, &QTimer::timeout, this, &AppController::persist);
    m_udpTimer.setInterval(40);
    connect(&m_udpTimer, &QTimer::timeout, this, &AppController::drainUdp);
    const auto path = ViewConfig::lastPath();
    restore(QFileInfo::exists(path) ? path : Example, true);
    m_mcpEnabled = startupMcp.hasEnabled ? startupMcp.enabled : m_view.mcpEnabled;
    m_mcpPort = startupMcp.hasPort ? startupMcp.port : m_view.mcpPort;
    m_mcpAllowWrite = startupMcp.hasAllowWrite ? startupMcp.allowWrite : m_view.mcpAllowWrite;
    m_mcp = new McpServer(this, this);
    connect(m_mcp, &McpServer::stateChanged, this, &AppController::mcpChanged);
    syncMcp();
    const auto presetsPath = ViewConfig::presetsPath();
    QString error;
    if (QFileInfo::exists(presetsPath) && !ViewConfig::loadPresets(presetsPath, m_presets, error)) {
        const auto warning = QStringLiteral("载入预设失败 · ") + error;
        QTimer::singleShot(0, this, [this, warning] { announce(warning, true); });
    }
    m_recording = {{"state", QStringLiteral("idle")}, {"rows", 0}, {"bytes", 0},
                   {"durationMs", 0}, {"directory", QString()}, {"canReplay", false},
                   {"message", QString()}, {"error", false}};
    resetPlayback();

    m_io.setObjectName(QStringLiteral("SirinLinkIO"));
    m_disk.setObjectName(QStringLiteral("SirinLinkStorage"));
    m_playerThread.setObjectName(QStringLiteral("SirinLinkReplay"));
    m_recorder->moveToThread(&m_disk);
    m_session->moveToThread(&m_io);
    m_player->moveToThread(&m_playerThread);
    connect(&m_io, &QThread::finished, m_session, &QObject::deleteLater);
    connect(&m_disk, &QThread::finished, m_recorder, &QObject::deleteLater);
    connect(&m_playerThread, &QThread::finished, m_player, &QObject::deleteLater);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &AppController::shutdown);

    wireLive();
    wireFiles();
    m_disk.start();
    m_io.start();
    m_playerThread.start();
    refreshPorts();
}

AppController::~AppController()
{
    shutdown();
}

void AppController::shutdown()
{
    if (m_exiting)
        return;
    m_exiting = true;
    m_mcp->stop();
    m_saveTimer->stop();
    m_udpTimer.stop();
    m_udpSocket.close();
    m_udpActive = false;
    persist();
    // Only application shutdown waits. Drain I/O before the disk barrier so
    // even the final partial batch arrives before metadata is committed.
    if (m_io.isRunning())
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->disconnectDevice(); },
                                  Qt::BlockingQueuedConnection);
    if (m_disk.isRunning())
        QMetaObject::invokeMethod(m_recorder, [r = m_recorder] {
            r->finish(QStringLiteral("应用已退出"));
        }, Qt::BlockingQueuedConnection);
    if (m_playerThread.isRunning())
        QMetaObject::invokeMethod(m_player, [p = m_player] { p->close(); }, Qt::BlockingQueuedConnection);
    m_io.quit();
    m_disk.quit();
    m_playerThread.quit();
    m_io.wait();
    m_disk.wait();
    m_playerThread.wait();
}

void AppController::wireLive()
{
    auto *client = m_session->client();
    connect(m_session, &Session::portsReady, this, [this](const QStringList &ports) {
        m_ports = ports;
        emit portsChanged();
        if (m_view.port.isEmpty() && !m_ports.isEmpty() && !connectedOrTrying()) {
            m_view.port = m_ports.constFirst();
            remember();
        }
    });
    connect(m_session, &Session::reset, this, &AppController::resetSession);
    connect(client, &sl::Client::notice, this, &AppController::announce);
    connect(client, &sl::Client::helloReady, this, [this](const sl::HelloInfo &h) {
        m_device.insert("protocol", int(h.version));
        m_device.insert("caps", sl::hex32(h.caps));
        m_device.insert("qosCount", int(h.qosCount));
        m_device.insert("maxPayload", int(h.maxPayload));
        m_device.insert("slots", int(h.txSlots));
        m_device.insert("cache", int(h.requestCache));
        m_device.insert("options", int(h.options));
        log(QStringLiteral("HELLO · SirinLink V%1 · %2").arg(h.version).arg(sl::hex32(h.caps)));
        emit deviceChanged();
    });
    connect(client, &sl::Client::identityReady, this, [this](const sl::Identity &id) {
        m_device.insert("serial", serialText(id));
        m_device.insert("serialHex", QString::fromLatin1(id.serial.toHex().toUpper()));
        m_device.insert("revision", id.revision);
        m_device.insert("storageStatus", int(id.storageStatus));
        emit deviceChanged();
    });
    connect(client, &sl::Client::stateReady, this, [this](const sl::ConfigState &s) {
        m_device.insert("generation", s.generation);
        m_device.insert("savedGeneration", s.savedGeneration);
        m_device.insert("storageRevision", s.storageRevision);
        m_device.insert("applicationId", sl::hex32(s.application));
        m_device.insert("compatibility", int(s.compatibility));
        m_device.insert("paramCount", int(s.count));
        m_device.insert("stateFlags", int(s.flags));
        m_device.insert("loaded", int(s.loaded));
        m_device.insert("defaulted", int(s.defaulted));
        m_device.insert("ignored", int(s.ignored));
        m_device.insert("lastLoad", int(s.lastLoad));
        m_device.insert("lastSave", int(s.lastSave));
        emit deviceChanged();
    });
    connect(client, &sl::Client::catalogReady, this, [this](quint32 hash, const sl::Channels &entries) {
        m_device.insert("catalogHash", sl::hex32(hash));
        m_catalog->populate(entries, m_view.traces);
        m_actualRates.clear();
        for (const auto &entry : entries)
            if (entry.currentHz)
                m_actualRates.insert(entry.index, entry.currentHz);
        m_baseRates = m_actualRates;
        setChassisChannels(entries);
        m_phase = QStringLiteral("live");
        m_detail = QStringLiteral("协议就绪 · %1 个变量").arg(entries.size());
        m_paramsBusy = true;
        m_paramResult = QStringLiteral("正在同步参数目录");
        log(m_detail);
        emit deviceChanged();
        emit connectionChanged();
        emit busyChanged();
        if (m_catalog->selectedCount() || m_catalog->activeCount())
            applyRates();
        else
            syncRates();
    });
    connect(client, &sl::Client::ratesDone, this,
            [this](const sl::Rates &rates, bool ok, const QString &message) {
        m_actualRates = rates;
        sl::Rates userRates;
        for (auto it = m_baseRates.cbegin(); it != m_baseRates.cend(); ++it)
            if (rates.contains(it.key()))
                userRates.insert(it.key(), rates.value(it.key()));
        if (!ok && m_manualRateChange)
            m_baseRates = userRates;
        m_catalog->setActual(userRates);
        m_ratesBusy = false;
        emit busyChanged();
        if (m_manualRateChange || !ok)
            announce(message, !ok);
        if (m_rateSyncPending) {
            m_rateSyncPending = false;
            syncRates();
        }
        emit ratesApplied(ok, message);
    });
    connect(client, &sl::Client::schemaReady, this,
            [this](quint32 hash, const sl::Parameters &parameters) {
        m_device.insert("layoutHash", sl::hex32(hash));
        m_parameters->populate(parameters);
        emit deviceChanged();
    });
    connect(client, &sl::Client::valuesReady, this, [this](const sl::Values &values) {
        m_parameters->setValues(values, m_preserveParameterEdits);
    });
    connect(client, &sl::Client::idsReady, m_parameters, &ParameterModel::setStableIds);
    connect(client, &sl::Client::parametersDone, this, [this](bool ok, const QString &message) {
        m_preserveParameterEdits = false;
        m_paramsBusy = false;
        m_paramResult = message;
        m_paramError = !ok;
        emit busyChanged();
        if (!ok)
            announce(message, true);
        else
            log(message);
        emit parametersFinished(ok, message);
    });
    connect(m_session, &Session::samplesReady, this,
            [this](quint64 epoch, const sl::Samples &samples, qint64 elapsed) {
        if (m_exiting)
            return;
        if (epoch == m_epoch && online()) {
            m_catalog->append(samples);
            m_catalog->advance(elapsed);
            updateChassisSamples(samples);
        }
        QMetaObject::invokeMethod(m_session, [s = m_session, epoch] { s->acknowledge(epoch); },
                                  Qt::QueuedConnection);
    });
    connect(m_session, &Session::statsReady, this, [this](const sl::LinkStats &s, quint64 drops) {
        m_stats = {
            {"rx", s.qos.rxFrames}, {"tx", s.qos.txFrames}, {"rxErrors", s.qos.rxErrors},
            {"txDrops", s.qos.txDrops}, {"gaps", s.gaps}, {"crc", s.decoder.crc},
            {"duplicates", s.duplicates}, {"outOfOrder", s.outOfOrder},
            {"hasExtendedQos", s.qos.hasExtended}, {"txQueueDrops", s.qos.txQueueDrops},
            {"uartTxErrors", s.qos.uartTxErrors}, {"uartTxAborts", s.qos.uartTxAborts},
            {"uartTxCompleted", s.qos.uartTxCompleted},
            {"cobs", s.decoder.cobs}, {"malformed", s.decoder.malformed + s.decoder.oversized},
            {"frames", s.decoder.frames}, {"invalid", s.invalid}, {"badPayloads", s.badPayloads},
            {"events", s.events}, {"unmatched", s.unmatched}, {"retries", s.retries},
            {"timeouts", s.timeouts}, {"displayDrops", drops}
        };
        emit statsChanged();
    });

    connect(m_catalog, &CatalogModel::problem, this, [this](const QString &s) { announce(s, true); });
    connect(m_catalog, &CatalogModel::preferencesChanged, this, [this] {
        m_catalog->collectStyles(m_view.traces);
        m_replayCatalog->applyStyles(m_view.traces);
        remember(false);
    });
    connect(m_replayCatalog, &CatalogModel::preferencesChanged, this, [this] {
        m_replayCatalog->collectStyles(m_view.traces, true);
        m_catalog->applyStyles(m_view.traces);
        remember(false);
    });
}

void AppController::wireFiles()
{
    connect(m_session, &Session::recordProgress, this,
            [this](const QString &dir, qint64 duration, qint64 rows, qint64 bytes) {
        if (m_recording.value("state").toString() == QStringLiteral("starting")) {
            m_recording.insert("state", QStringLiteral("recording"));
            log(QStringLiteral("开始录制 · ") + dir);
        }
        m_recording.insert("directory", dir);
        m_recording.insert("durationMs", duration);
        m_recording.insert("rows", rows);
        m_recording.insert("bytes", bytes);
        emit recordingChanged();
    });
    connect(m_session, &Session::recordFinished, this,
            [this](const QString &dir, const QString &message, bool error) {
        m_recording.insert("state", QStringLiteral("idle"));
        m_recording.insert("directory", dir);
        m_recording.insert("message", message);
        m_recording.insert("error", error);
        m_recording.insert("canReplay", !dir.isEmpty() && m_recording.value("rows").toLongLong() > 0);
        if (!dir.isEmpty()) {
            const auto reportPath = QDir(dir).filePath(QStringLiteral("quality_report.json"));
            QFile file(reportPath);
            if (file.open(QIODevice::ReadOnly)) {
                const auto doc = QJsonDocument::fromJson(file.readAll());
                if (doc.isObject())
                    m_recording.insert("quality", qualitySummary(doc.object(), reportPath));
            }
        }
        emit recordingChanged();
        announce(message, error);
    });

    connect(m_player, &ReplayTransport::cleared, this, &AppController::resetPlayback);
    connect(m_player, &ReplayTransport::progress, this, [this](int percent) {
        m_replay.insert("progress", percent);
        m_replay.insert("loading", true);
        emit replayChanged();
    });
    connect(m_player, &ReplayTransport::indexed, this,
            [this](const sl::Channels &channels, qint64 duration) {
        m_replayCatalog->populate(channels, m_view.traces, true);
        m_replay.insert("durationMs", double(duration) / 1000.0);
        m_replay.insert("loading", false);
        m_replay.insert("ready", true);
        const auto report = recording::analyzeRecording(m_playbackPath, m_view.gapFactor);
        m_replay.insert("quality", qualitySummary(report));
        log(QStringLiteral("已加载回放 · %1 路").arg(channels.size()));
        emit replayChanged();
    });
    connect(m_player, &ReplayTransport::failed, this, [this](const QString &message) {
        m_replay.insert("error", message);
        m_replay.insert("loading", false);
        emit replayChanged();
        announce(message, true);
    });
    connect(m_player, &ReplayTransport::resetSamples, m_replayCatalog, &CatalogModel::clearHistory);
    connect(m_player, &ReplayTransport::samplesReady, m_replayCatalog, &CatalogModel::append);
    connect(m_player, &ReplayTransport::positionChanged, this,
            [this](qint64 position, bool playing, bool seeking) {
        m_replay.insert("positionMs", double(position) / 1000.0);
        m_replay.insert("playing", playing);
        m_replay.insert("seeking", seeking);
        if (!seeking)
            m_replayCatalog->advance(position, !playing);
        emit replayChanged();
    });
}

void AppController::resetSession(quint64 epoch, const QString &phase,
                                 const QString &detail, int reconnects)
{
    m_epoch = epoch;
    const bool ratesPending = m_ratesBusy;
    const bool parametersPending = m_paramsBusy;
    m_preserveParameterEdits = false;
    m_phase = phase;
    m_detail = detail;
    m_reconnects = reconnects;
    if (!connectedOrTrying())
        m_endpoint.clear();
    m_catalog->populate({}, {});
    m_vehicleMotorStatus = {};
    m_chassisChannels = {};
    m_actualRates.clear();
    m_baseRates.clear();
    m_rateSyncPending = false;
    m_manualRateChange = false;
    m_parameters->populate({});
    m_device.clear();
    m_stats.clear();
    m_ratesBusy = m_paramsBusy = m_paramError = false;
    m_paramResult.clear();
    log(detail);
    emit connectionChanged();
    emit deviceChanged();
    emit statsChanged();
    emit busyChanged();
    if (ratesPending)
        emit ratesApplied(false, detail);
    if (parametersPending)
        emit parametersFinished(false, detail);
}

void AppController::log(const QString &message)
{
    m_journal.prepend(QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + message);
    if (m_journal.size() > 60)
        m_journal.removeLast();
    emit journalChanged();
}

void AppController::announce(const QString &message, bool error)
{
    log(message);
    emit notification(message, error);
}

bool AppController::serialAvailable() const
{
#ifdef SKYWALKER_SERIAL
    return true;
#else
    return false;
#endif
}

void AppController::refreshPorts()
{
    if (!m_exiting)
        QMetaObject::invokeMethod(m_session, [s = m_session] { s->enumerate(); }, Qt::QueuedConnection);
}

void AppController::setMock(bool mock)
{
    setSource(mock ? QStringLiteral("mock") : QStringLiteral("serial"));
}

void AppController::setSource(const QString &source)
{
    if (connectedOrTrying())
        return;
    if (source != QStringLiteral("mock") && source != QStringLiteral("serial")
        && source != QStringLiteral("udp"))
        return;
    if (source == QStringLiteral("serial") && !serialAvailable())
        return;
    m_view.source = source;
    m_view.mock = source == QStringLiteral("mock");
    remember();
}

void AppController::setPort(const QString &port)
{
    if (connectedOrTrying() || port.size() > 512)
        return;
    m_view.port = port.trimmed();
    remember();
}

void AppController::setBaud(int baud)
{
    if (connectedOrTrying() || (baud != 115200 && baud != 921600))
        return;
    m_view.baud = baud;
    remember();
}

void AppController::setUdpPort(int port)
{
    if (connectedOrTrying() || port < 1024 || port > 65535)
        return;
    if (m_view.udpPort != port) {
        m_view.udpPort = port;
        remember();
    }
}

void AppController::connectDevice()
{
    if (connectedOrTrying() || m_exiting)
        return;
    if (m_view.source == QStringLiteral("udp")) {
        startUdp();
        return;
    }
    const bool isMock = m_view.source == QStringLiteral("mock");
    if (!isMock && (!serialAvailable() || m_view.port.isEmpty())) {
        announce(QStringLiteral("请先选择串口或切换数据源"), true);
        return;
    }
    m_serialBaud = isMock ? 0 : m_view.baud;
    m_endpoint = isMock ? QStringLiteral("内置模拟设备")
        : QStringLiteral("%1 · %2").arg(m_view.port).arg(m_view.baud);
    m_phase = QStringLiteral("opening");
    m_detail = QStringLiteral("正在打开连接");
    emit connectionChanged();
    QMetaObject::invokeMethod(m_session,
        [s = m_session, isMock, port = m_view.port, baud = m_view.baud] {
            s->connectDevice(isMock, port, baud);
        }, Qt::QueuedConnection);
}

void AppController::disconnectDevice()
{
    if (!connectedOrTrying() || m_exiting)
        return;
    if (m_udpActive) {
        stopUdp(QStringLiteral("已停止 UDP 监听"));
        return;
    }
    m_phase = QStringLiteral("closing");
    m_detail = QStringLiteral("正在断开");
    emit connectionChanged();
    QMetaObject::invokeMethod(m_session, [s = m_session] { s->disconnectDevice(); }, Qt::QueuedConnection);
}

void AppController::startUdp()
{
    m_udpTimer.stop();
    m_udpSocket.close();
    if (!m_udpSocket.bind(QHostAddress::LocalHost, quint16(m_view.udpPort), QAbstractSocket::DontShareAddress)) {
        announce(QStringLiteral("无法监听 127.0.0.1:%1 · %2").arg(m_view.udpPort).arg(m_udpSocket.errorString()), true);
        return;
    }
    m_udpActive = true;
    m_udpChannels.clear();
    m_udpDefs.clear();
    m_udpSequence = 0;
    m_udpPackets = 0;
    m_udpBadPayloads = 0;
    m_catalog->populate({}, {}, true);
    m_vehicleMotorStatus = {};
    m_chassisChannels = {};
    m_actualRates.clear();
    m_baseRates.clear();
    m_parameters->populate({});
    m_ratesBusy = m_paramsBusy = m_paramError = false;
    m_paramResult.clear();
    m_serialBaud = 0;
    m_reconnects = 0;
    m_endpoint = QStringLiteral("UDP 127.0.0.1:%1").arg(m_view.udpPort);
    m_phase = QStringLiteral("live");
    m_detail = QStringLiteral("正在监听 UDP JSON · 等待数据包");
    m_device = {{"protocol", QStringLiteral("UDP JSON")},
                {"serial", QStringLiteral("127.0.0.1:%1").arg(m_view.udpPort)}};
    m_stats = {{"frames", 0}, {"events", 0}, {"badPayloads", 0}};
    m_udpClock.start();
    m_udpTimer.start();
    log(QStringLiteral("UDP JSON 监听中 · 127.0.0.1:%1").arg(m_view.udpPort));
    emit connectionChanged();
    emit deviceChanged();
    emit statsChanged();
    emit busyChanged();
}

void AppController::stopUdp(const QString &detail)
{
    m_udpTimer.stop();
    m_udpSocket.close();
    m_udpActive = false;
    m_udpChannels.clear();
    m_udpDefs.clear();
    m_phase = QStringLiteral("idle");
    m_detail = detail;
    m_endpoint.clear();
    m_catalog->populate({}, {});
    m_vehicleMotorStatus = {};
    m_chassisChannels = {};
    m_device.clear();
    m_stats.clear();
    log(detail);
    emit connectionChanged();
    emit deviceChanged();
    emit statsChanged();
}

void AppController::drainUdp()
{
    if (!m_udpActive || m_exiting)
        return;
    const qint64 elapsed = m_udpClock.nsecsElapsed() / 1000;
    sl::Samples batch;
    bool schemaChanged = false;
    bool hadPacket = false;
    for (int i = 0; i < 32 && m_udpSocket.hasPendingDatagrams(); ++i) {
        const auto size = m_udpSocket.pendingDatagramSize();
        QByteArray data(qMin<qint64>(qMax<qint64>(size, 1), MaxUdpPacket), Qt::Uninitialized);
        const auto got = m_udpSocket.readDatagram(data.data(), data.size());
        if (got <= 0 || size > MaxUdpPacket) {
            ++m_udpBadPayloads;
            continue;
        }
        data.resize(got);
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) {
            ++m_udpBadPayloads;
            continue;
        }
        QMap<QString, double> values;
        flattenUdpJson(doc.object(), {}, values, 0);
        if (values.isEmpty()) {
            ++m_udpBadPayloads;
            continue;
        }
        hadPacket = true;
        ++m_udpPackets;
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            if (!m_udpChannels.contains(it.key()) && m_udpDefs.size() < MaxUdpChannels) {
                const auto index = quint16(m_udpDefs.size());
                m_udpChannels.insert(it.key(), index);
                m_udpDefs.append(sl::Channel{index, sl::Type::Float, 200, 50, 2, it.key(), {}});
                schemaChanged = true;
            }
        }
        if (schemaChanged) {
            m_catalog->populate(m_udpDefs, m_view.traces, true);
            setChassisChannels(m_udpDefs);
            m_detail = QStringLiteral("UDP JSON 就绪 · %1 路变量").arg(m_udpDefs.size());
            emit connectionChanged();
            schemaChanged = false;
        }
        ++m_udpSequence;
        for (auto it = values.cbegin(); it != values.cend(); ++it) {
            const auto key = m_udpChannels.constFind(it.key());
            if (key != m_udpChannels.cend())
                batch.append(sl::Sample{key.value(), sl::Type::Float, true, m_udpSequence,
                                        quint64(elapsed), it.value(), elapsed, 0});
        }
    }
    if (!batch.isEmpty()) {
        m_catalog->append(batch);
        updateChassisSamples(batch);
    }
    m_catalog->advance(elapsed);
    if (hadPacket || m_udpBadPayloads) {
        m_stats = {{"frames", m_udpPackets}, {"events", m_udpPackets}, {"badPayloads", m_udpBadPayloads}};
        emit statsChanged();
    }
}

void AppController::post(const std::function<void(sl::Client *)> &fn)
{
    if (!online() || m_udpActive || m_exiting)
        return;
    QMetaObject::invokeMethod(m_session, [s = m_session, epoch = m_epoch, fn] {
        if (s->current(epoch))
            fn(s->client());
    }, Qt::QueuedConnection);
}

void AppController::applyRates()
{
    if (!online() || m_udpActive || m_ratesBusy)
        return;
    if (!m_catalog->rateError().isEmpty()) {
        announce(m_catalog->rateError(), true);
        return;
    }
    m_catalog->collectStyles(m_view.traces);
    remember(false);
    if (m_serialBaud && m_catalog->minimumBitRate() > m_serialBaud)
        log(QStringLiteral("订阅估算带宽超出当前串口速率，可能丢帧"));
    m_baseRates = m_catalog->desiredRates();
    syncRates(true);
}

void AppController::setChassisChannels(const sl::Channels &entries)
{
    m_vehicleMotorStatus = {};
    m_chassisChannels = {};
    for (const auto &entry : entries) {
        if (entry.name == QStringLiteral("vehicle.motor_status") && (entry.type == sl::Type::UInt || m_udpActive)
            && entry.maxHz >= 5) {
            m_vehicleMotorStatus.index = entry.index;
            break;
        }
    }
    const auto findFloat = [&entries](const QString &name) -> int {
        for (const auto &entry : entries) {
            if (entry.name == name && entry.type == sl::Type::Float && entry.maxHz >= 5)
                return entry.index;
        }
        return -1;
    };
    const auto bind = [&](int slot, const QString &primary, const QString &fallback = {}) {
        int idx = findFloat(primary);
        if (idx < 0 && !fallback.isEmpty())
            idx = findFloat(fallback);
        m_chassisChannels[slot].index = idx;
    };
    for (int i = 0; i < 4; ++i) {
        bind(i, QStringLiteral("swerve.steer%1_angle").arg(i));
        bind(i + 4, QStringLiteral("swerve.drive%1_vel").arg(i));
    }
    bind(8, QStringLiteral("motor.bigyaw_torque"), QStringLiteral("bigyaw.actual_rate"));
    bind(9, QStringLiteral("motor.yaw_vel"), QStringLiteral("gimbal.joint_angle"));
    bind(10, QStringLiteral("motor.pitch_vel"), QStringLiteral("gimbal.pitch_joint"));
    bind(11, QStringLiteral("shooter.fric_l_vel"));
    bind(12, QStringLiteral("shooter.fric_r_vel"));
    bind(13, QStringLiteral("shooter.dial_vel"));
}

void AppController::updateChassisSamples(const sl::Samples &samples)
{
    for (const auto &sample : samples) {
        if (sample.index == m_vehicleMotorStatus.index && (sample.type == sl::Type::UInt || m_udpActive)) {
            m_vehicleMotorStatus.latest = sample;
            if (m_udpActive && (sample.value < 0 || sample.value > 4294967295.0
                                || std::trunc(sample.value) != sample.value))
                m_vehicleMotorStatus.latest.valid = false;
            m_vehicleMotorStatus.received = true;
            continue;
        }
        for (auto &channel : m_chassisChannels) {
            if (channel.index == sample.index && sample.type == sl::Type::Float) {
                channel.latest = sample;
                channel.received = true;
                break;
            }
        }
    }
}

bool AppController::hasSubscribedMotorChannel(int slot) const
{
    if (slot < 0 || slot >= int(m_chassisChannels.size()))
        return false;
    const int index = hasPackedMotorStatus() ? m_vehicleMotorStatus.index : m_chassisChannels[slot].index;
    return index >= 0 && (m_udpActive || m_actualRates.contains(index));
}

void AppController::setChassisVisible(bool visible)
{
    if (m_chassisVisible == visible)
        return;
    m_chassisVisible = visible;
    syncRates();
}

QVariantList AppController::chassisStatus() const
{
    QVariantList result;
    if (m_vehicleMotorStatus.index >= 0) {
        const bool subscribed = m_udpActive || m_actualRates.contains(m_vehicleMotorStatus.index);
        const bool fresh = online() && m_vehicleMotorStatus.received && subscribed
                           && m_vehicleMotorStatus.latest.valid
                           && m_catalog->nowUs() - m_vehicleMotorStatus.latest.elapsedUs <= 1'000'000;
        const auto packed = fresh ? static_cast<quint32>(m_vehicleMotorStatus.latest.value) : 0u;
        for (int i = 0; i < 14; ++i) {
            const quint32 state = (packed >> (i * 2)) & 0x3u;
            result.append(state <= 2u ? int(state) : 0);
        }
        return result;
    }
    for (const auto &channel : m_chassisChannels) {
        // Invalid *received* feedback means offline/unavailable at the source.
        // Missing or stale data (including a disconnected USB link) stays unknown.
        const bool subscribed = m_udpActive || m_actualRates.contains(channel.index);
        const bool fresh = online() && channel.received && subscribed
                           && m_catalog->nowUs() - channel.latest.elapsedUs <= 1'000'000;
        result.append(!fresh ? 0 : channel.latest.valid ? 1 : 2);
    }
    return result;
}

bool AppController::chassisDetailCandidate() const
{
    return QThread::idealThreadCount() >= 8;
}

void AppController::syncRates(bool userAction)
{
    if (!online() || m_udpActive)
        return;
    if (m_ratesBusy) {
        m_rateSyncPending = true;
        return;
    }
    auto target = m_baseRates;
    int total = 0;
    for (auto rate : target)
        total += rate;
    if (m_chassisVisible) {
        if (m_vehicleMotorStatus.index >= 0) {
            if (!target.contains(m_vehicleMotorStatus.index)
                && target.size() < sl::MaxSubscriptionItems && total + 5 <= sl::TotalRate) {
                target.insert(m_vehicleMotorStatus.index, 5);
                total += 5;
            }
        } else {
            for (const auto &channel : m_chassisChannels) {
                if (channel.index >= 0 && !target.contains(channel.index)
                    && target.size() < sl::MaxSubscriptionItems && total + 5 <= sl::TotalRate) {
                    target.insert(channel.index, 5);
                    total += 5;
                }
            }
        }
    }
    if (target == m_actualRates) {
        // A page-only channel can be added to the user's plot at the same rate
        // without issuing a redundant command to the device.
        m_catalog->setActual(m_baseRates);
        return;
    }
    m_manualRateChange = userAction;
    m_ratesBusy = true;
    emit busyChanged();
    post([target](sl::Client *c) { c->setRates(target); });
}

void AppController::cancelAll()
{
    if (online() && !m_udpActive && !m_ratesBusy) {
        m_catalog->preset(0);
        applyRates();
    }
}

void AppController::readParameters()
{
    readParameters(false);
}

void AppController::readParameters(bool preserveEdits)
{
    if (!online() || m_udpActive || m_paramsBusy)
        return;
    m_preserveParameterEdits = preserveEdits;
    m_paramsBusy = true;
    m_paramError = false;
    m_paramResult = QStringLiteral("正在读取参数");
    emit busyChanged();
    post([](sl::Client *c) { c->readParameters(); });
}

void AppController::writeParameters()
{
    if (!online() || m_udpActive || m_paramsBusy || !m_parameters->canWrite())
        return;
    m_paramsBusy = true;
    m_paramError = false;
    m_paramResult = QStringLiteral("正在写入，等待设备确认");
    emit busyChanged();
    post([values = m_parameters->changes()](sl::Client *c) { c->writeParameters(values); });
}

void AppController::echo(const QString &message)
{
    post([bytes = message.toUtf8()](sl::Client *c) { c->echo(bytes); });
}

void AppController::resetQos()
{
    post([](sl::Client *c) { c->resetQos(); });
}

QVariantMap AppController::view() const
{
    return {{"mock", m_view.mock}, {"source", m_view.source}, {"port", m_view.port},
            {"baud", m_view.baud}, {"udpPort", m_view.udpPort},
            {"mcpEnabled", m_mcpEnabled}, {"mcpPort", m_mcpPort},
            {"mcpAllowWrite", m_mcpAllowWrite},
            {"width", m_view.width}, {"height", m_view.height}, {"maximized", m_view.maximized},
            {"page", m_view.page}, {"catalogWidth", m_view.catalogWidth},
            {"catalogVisible", m_view.catalogVisible}, {"stacked", m_view.stacked},
            {"useDeviceTime", m_view.useDeviceTime}, {"gapFactor", m_view.gapFactor},
            {"seconds", m_view.seconds}, {"recordDirectory", m_view.recordDirectory}};
}

bool AppController::mcpRunning() const { return m_mcp->isRunning(); }
QString AppController::mcpUrl() const { return m_mcp->url(); }
QString AppController::mcpStatus() const { return m_mcp->statusText(); }
int AppController::mcpRequests() const { return m_mcp->requestCount(); }

void AppController::syncMcp()
{
    if (m_mcpEnabled) {
        if (!m_mcp->start(quint16(m_mcpPort))) {
            m_mcpEnabled = false;
            announce(QStringLiteral("MCP 启动失败 · ") + m_mcp->statusText(), true);
        }
    } else {
        m_mcp->stop();
    }
    emit mcpChanged();
}

void AppController::setMcpEnabled(bool enabled)
{
    m_mcpEnabled = enabled;
    syncMcp();
    m_view.mcpEnabled = m_mcpEnabled;
    remember();
}

void AppController::setMcpPort(int port)
{
    if (port < 1024 || port > 65535 || port == m_mcpPort)
        return;
    m_mcpPort = port;
    m_view.mcpPort = port;
    syncMcp();
    remember();
}

void AppController::setMcpAllowWrite(bool allow)
{
    m_mcpAllowWrite = allow;
    m_view.mcpAllowWrite = allow;
    remember();
    emit mcpChanged();
}

void AppController::copyMcpUrl()
{
    QGuiApplication::clipboard()->setText(mcpUrl());
    announce(QStringLiteral("已复制 MCP 地址 · ") + mcpUrl());
}

QString AppController::configPath() const
{
    return QDir::toNativeSeparators(ViewConfig::lastPath());
}

void AppController::setPage(int page)
{
    if (page >= 0 && page <= 4 && page != m_view.page) {
        m_view.page = page;
        remember();
    }
}

void AppController::setSeconds(int seconds)
{
    if (ViewConfig::validSeconds(seconds) && seconds != m_view.seconds) {
        m_view.seconds = seconds;
        remember();
    }
}

void AppController::setUseDeviceTime(bool enabled)
{
    if (m_view.useDeviceTime == enabled)
        return;
    m_view.useDeviceTime = enabled;
    m_catalog->setUseDeviceTime(enabled);
    m_replayCatalog->setUseDeviceTime(enabled);
    emit viewChanged();
    remember(false);
}

void AppController::setGapFactor(double factor)
{
    if (!ViewConfig::validGapFactor(factor) || m_view.gapFactor == factor)
        return;
    m_view.gapFactor = factor;
    m_catalog->setGapFactor(factor);
    m_replayCatalog->setGapFactor(factor);
    emit viewChanged();
    remember(false);
}

void AppController::setStacked(bool stacked)
{
    if (stacked != m_view.stacked) {
        m_view.stacked = stacked;
        remember();
    }
}

void AppController::showCatalog(bool visible)
{
    if (visible != m_view.catalogVisible) {
        m_view.catalogVisible = visible;
        remember();
    }
}

void AppController::setCatalogWidth(int width)
{
    width = std::clamp(width, 360, 800);
    if (width != m_view.catalogWidth) {
        m_view.catalogWidth = width;
        remember();
    }
}

void AppController::rememberWindow(int width, int height, bool maximized)
{
    m_view.maximized = maximized;
    if (!maximized) {
        m_view.width = std::clamp(width, 320, 32768);
        m_view.height = std::clamp(height, 320, 32768);
    }
    remember(false);
}

void AppController::remember(bool notify)
{
    if (notify)
        emit viewChanged();
    if (!m_exiting && m_saveAllowed)
        m_saveTimer->start();
}

void AppController::persist()
{
    if (!m_saveAllowed)
        return;
    QString error;
    if (!m_view.save(ViewConfig::lastPath(), error)) {
        m_saveAllowed = false;
        announce(QStringLiteral("自动保存失败 · ") + error, true);
    }
}

void AppController::defaultFolder()
{
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    if (!m_view.recordDirectory.isEmpty())
        return;
#endif
    // Recompute the sandbox path on each restore, including desktop view imports.
#ifdef Q_OS_ANDROID
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#else
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
#endif
    m_view.recordDirectory = QDir(documents.isEmpty() ? QDir::homePath() : documents)
        .filePath(QStringLiteral("SkyWalker"));
}

void AppController::restore(const QString &path, bool startup)
{
    QString error;
    ViewConfig next;
    if (!ViewConfig::load(path, next, error)) {
        if (!startup) {
            announce(QStringLiteral("载入视图失败 · ") + error, true);
            return;
        }
        // Preserve an unreadable user file until the user explicitly imports
        // or exports a view. Never overwrite it with built-in defaults at exit.
        m_saveAllowed = false;
        const auto warning = QStringLiteral("恢复视图失败，暂停自动保存 · ") + error;
        QTimer::singleShot(0, this, [this, warning] { announce(warning, true); });
        ViewConfig::load(Example, next, error);
    } else {
        m_saveAllowed = true;
    }
    m_view = std::move(next);
    for (auto *model : {m_catalog, m_replayCatalog}) {
        model->setUseDeviceTime(m_view.useDeviceTime);
        model->setGapFactor(m_view.gapFactor);
    }
    if (!serialAvailable() && m_view.source == QStringLiteral("serial")) {
        m_view.source = QStringLiteral("mock");
        m_view.mock = true;
    }
    defaultFolder();
    if (!startup) {
        m_mcpEnabled = m_view.mcpEnabled;
        m_mcpPort = m_view.mcpPort;
        m_mcpAllowWrite = m_view.mcpAllowWrite;
        syncMcp();
        m_catalog->applyStyles(m_view.traces);
        m_replayCatalog->applyStyles(m_view.traces);
        remember();
        emit viewRestored();
        announce(connectedOrTrying()
            ? QStringLiteral("视图已载入，订阅请点应用，连接设置下次生效")
            : QStringLiteral("视图已载入"));
    }
}

void AppController::saveView(const QUrl &file)
{
    const auto path = filePath(file);
    QString error;
    if (!m_view.save(path, error)) {
        announce(QStringLiteral("保存视图失败 · ") + error, true);
        return;
    }
    m_saveAllowed = true;
    remember(false);
    announce(QStringLiteral("视图已保存 · ") + QFileInfo(path).fileName());
}

void AppController::loadView(const QUrl &file)
{
    restore(filePath(file), false);
}

void AppController::exampleView()
{
    restore(Example, false);
}

QVariantList AppController::presets() const
{
    QVariantList result;
    for (const auto &preset : m_presets) {
        int selected = 0;
        for (const auto &style : preset.traces) {
            if (style.selected)
                ++selected;
        }
        result.append(QVariantMap{{"name", preset.name}, {"traceCount", selected},
                                  {"stacked", preset.stacked}, {"seconds", preset.seconds}});
    }
    return result;
}

int AppController::presetIndex(const QString &name) const
{
    for (int i = 0; i < m_presets.size(); ++i) {
        if (m_presets.at(i).name == name)
            return i;
    }
    return -1;
}

bool AppController::persistPresets(const QList<ViewPreset> &previous)
{
    QString error;
    if (!ViewConfig::savePresets(ViewConfig::presetsPath(), m_presets, error)) {
        m_presets = previous;
        announce(QStringLiteral("保存预设失败 · ") + error, true);
        return false;
    }
    emit presetsChanged();
    return true;
}

bool AppController::savePreset(const QString &name)
{
    const auto trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 64) {
        announce(QStringLiteral("请输入 1 至 64 个字符的预设名称"), true);
        return false;
    }
    if (m_catalog->rowCountValue() > 0)
        m_catalog->collectStyles(m_view.traces);
    const ViewPreset preset{trimmed, m_view.stacked, m_view.seconds, m_view.catalogWidth,
                            m_view.catalogVisible, m_view.traces};
    const auto previous = m_presets;
    const int index = presetIndex(trimmed);
    if (index < 0)
        m_presets.append(preset);
    else
        m_presets[index] = preset;
    if (!persistPresets(previous))
        return false;
    announce(QStringLiteral("预设已保存 · ") + trimmed);
    return true;
}

void AppController::applyPreset(const QString &name)
{
    const int index = presetIndex(name);
    if (index < 0)
        return;
    const auto preset = m_presets.at(index);
    m_view.stacked = preset.stacked;
    m_view.seconds = preset.seconds;
    m_view.catalogWidth = preset.catalogWidth;
    m_view.catalogVisible = preset.catalogVisible;
    m_view.traces = preset.traces;
    m_catalog->applyStyles(m_view.traces);
    m_replayCatalog->applyStyles(m_view.traces);
    remember();
    if (online() && !m_ratesBusy && m_catalog->pendingChanges() && m_catalog->rateError().isEmpty())
        applyRates();
    announce(QStringLiteral("已应用预设 · ") + preset.name);
}

void AppController::deletePreset(const QString &name)
{
    const int index = presetIndex(name);
    if (index < 0)
        return;
    const auto previous = m_presets;
    m_presets.removeAt(index);
    if (persistPresets(previous))
        announce(QStringLiteral("已删除预设 · ") + name);
}

void AppController::exportPreset(const QString &name, const QUrl &file)
{
    const auto path = filePath(file);
    QString error;
    bool saved;
    if (name.isEmpty()) {
        if (m_presets.isEmpty()) {
            announce(QStringLiteral("暂无可导出的预设"), true);
            return;
        }
        saved = ViewConfig::savePresets(path, m_presets, error);
    } else {
        const int index = presetIndex(name);
        if (index < 0) {
            announce(QStringLiteral("找不到预设 · ") + name, true);
            return;
        }
        saved = ViewConfig::exportPreset(path, m_presets.at(index), m_view, error);
    }
    if (!saved) {
        announce(QStringLiteral("导出预设失败 · ") + error, true);
        return;
    }
    announce(QStringLiteral("预设已导出 · ") + QFileInfo(path).fileName());
}

void AppController::importPresets(const QUrl &file)
{
    const auto path = filePath(file);
    QList<ViewPreset> incoming;
    QString error;
    if (!ViewConfig::importPresets(path, incoming, error)) {
        announce(QStringLiteral("导入预设失败 · ") + error, true);
        return;
    }
    const auto previous = m_presets;
    QSet<QString> names;
    for (const auto &preset : previous)
        names.insert(preset.name);
    for (auto &preset : incoming) {
        const auto original = preset.name;
        for (int n = 2; names.contains(preset.name); ++n) {
            const auto suffix = QStringLiteral(" (%1)").arg(n);
            preset.name = original.left(64 - suffix.size()) + suffix;
        }
        names.insert(preset.name);
        m_presets.append(std::move(preset));
    }
    if (persistPresets(previous))
        announce(QStringLiteral("已导入 %1 个预设").arg(incoming.size()));
}

QUrl AppController::recordFolder() const
{
    QDir directory(m_view.recordDirectory);
    if (!directory.exists())
        directory.cdUp();
    return QUrl::fromLocalFile(directory.exists() ? directory.absolutePath() : QDir::homePath());
}

bool AppController::openRecordDirectory(const QString &path)
{
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    Q_UNUSED(path);
    return false;
#else
    QString dir = path;
    if (dir.isEmpty())
        dir = m_recording.value(QStringLiteral("directory")).toString();
    if (dir.isEmpty())
        dir = m_view.recordDirectory;
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(QDir(dir).absolutePath()));
#endif
}

QVariantList AppController::localRecordings() const
{
    QVariantList recordings;
    const QDir root(m_view.recordDirectory);
    const auto sessions = root.entryList({QStringLiteral("SL2_*")}, QDir::Dirs | QDir::NoSymLinks,
                                         QDir::Name | QDir::Reversed);
    for (const auto &name : sessions) {
        const auto csv = root.filePath(name + QStringLiteral("/telemetry.csv"));
        if (QFileInfo(csv).isFile())
            recordings.append(QVariantMap{{"name", name}, {"url", QUrl::fromLocalFile(csv)}});
    }
    return recordings;
}

void AppController::chooseRecordFolder(const QUrl &folder)
{
    const auto dir = filePath(folder);
    if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
        announce(QStringLiteral("请选择本地目录"), true);
        return;
    }
    m_view.recordDirectory = dir;
    remember();
}

void AppController::setRecordMinutes(int minutes)
{
    if (minutes >= 0 && minutes != m_recordMinutes) {
        m_recordMinutes = minutes;
        emit recordLimitsChanged();
    }
}

void AppController::setRecordMiB(int mebibytes)
{
    if (mebibytes >= 0 && mebibytes != m_recordMiB) {
        m_recordMiB = mebibytes;
        emit recordLimitsChanged();
    }
}

void AppController::startQuickRecording()
{
    startRecording(m_recordMinutes, m_recordMiB);
}

void AppController::startRecording(int minutes, int mebibytes)
{
    if (!online() || m_recording.value("state").toString() != QStringLiteral("idle"))
        return;
    if (m_udpActive) {
        announce(QStringLiteral("UDP JSON 只读源暂不支持录制"), true);
        return;
    }
    if (minutes < 0 || mebibytes < 0) {
        announce(QStringLiteral("录制上限不能为负数"), true);
        return;
    }
    recording::Options options;
    options.directory = m_view.recordDirectory;
    options.maxMs = qint64(minutes) * 60000;
    options.maxBytes = qint64(mebibytes) * 1024 * 1024;
    m_recording = {{"state", QStringLiteral("starting")}, {"rows", 0}, {"bytes", 0},
                   {"durationMs", 0}, {"directory", QString()}, {"canReplay", false},
                   {"message", QString()}, {"error", false}};
    if (minutes != m_recordMinutes || mebibytes != m_recordMiB) {
        m_recordMinutes = minutes;
        m_recordMiB = mebibytes;
        emit recordLimitsChanged();
    }
    emit recordingChanged();
    QMetaObject::invokeMethod(m_session, [s = m_session, epoch = m_epoch, options] {
        s->beginRecording(epoch, options);
    }, Qt::QueuedConnection);
}

void AppController::stopRecording()
{
    if (m_recording.value("state").toString() != QStringLiteral("recording"))
        return;
    m_recording.insert("state", QStringLiteral("stopping"));
    emit recordingChanged();
    QMetaObject::invokeMethod(m_session, [s = m_session] {
        s->stopRecording(QStringLiteral("录制已完成"));
    }, Qt::QueuedConnection);
}

void AppController::openLastRecording()
{
    if (!m_recording.value("canReplay").toBool())
        return;
    const QDir folder(m_recording.value("directory").toString());
    setPage(4);
    loadReplay(QUrl::fromLocalFile(folder.filePath(QStringLiteral("telemetry.csv"))));
}

void AppController::resetPlayback()
{
    m_replayCatalog->populate({}, {}, true);
    m_replay = {{"path", m_playbackPath}, {"loading", false}, {"progress", 0}, {"ready", false},
                {"positionMs", 0.0}, {"durationMs", 0.0}, {"playing", false}, {"seeking", false},
                {"speed", m_speed}, {"error", QString()}};
    emit replayChanged();
}

void AppController::loadReplay(const QUrl &file)
{
    const QString path = filePath(file);
    if (path.isEmpty() || (file.isLocalFile() && !QFileInfo(path).isFile())) {
        announce(QStringLiteral("请选择可读取的本地 CSV 文件"), true);
        return;
    }
    if (m_recording.value("state").toString() != QStringLiteral("idle")
        && QFileInfo(path) == QFileInfo(QDir(m_recording.value("directory").toString())
                                          .filePath(QStringLiteral("telemetry.csv")))) {
        announce(QStringLiteral("请先停止当前文件的录制"), true);
        return;
    }
    m_playbackPath = path;
    m_replay.remove("quality");
    m_replay.insert("loading", true);
    emit replayChanged();
    QMetaObject::invokeMethod(m_player, [p = m_player, path] { p->load(path); }, Qt::QueuedConnection);
}

QVariantMap AppController::analyzeCurrentReplay() const
{
    if (m_playbackPath.isEmpty() || !m_replay.value("ready").toBool()
        || m_replay.value("loading").toBool()) {
        return {{"ok", false}, {"message", QStringLiteral("请先加载回放文件")}, {"summary", QString()}};
    }

    const auto report = recording::analyzeRecording(m_playbackPath, m_view.gapFactor);
    const QDir folder = QFileInfo(m_playbackPath).absoluteDir();
    QString error;
    if (!recording::saveQualityReport(folder.absolutePath(), report, &error)) {
        return {{"ok", false}, {"message", QStringLiteral("质量报告导出失败：%1").arg(error)},
                {"summary", QString()}};
    }

    const auto quality = qualitySummary(report);
    QString summary = QStringLiteral("时间缺口 %1 处").arg(quality.value("totalTimeGaps").toLongLong());
    const QString channel = quality.value("worstChannel").toString();
    if (!channel.isEmpty()) {
        summary += QStringLiteral("\n最差通道 %1 · P99 %2 ms · 最大间隔 %3 ms")
                       .arg(channel)
                       .arg(quality.value("worstP99Ms").toDouble(), 0, 'f', 2)
                       .arg(quality.value("worstMaxMs").toDouble(), 0, 'f', 2);
    }
    if (quality.value("rxBinPresent").toBool()) {
        summary += QStringLiteral("\n事件序号缺口 %1 · COBS 错误 %2 · CRC 错误 %3")
                       .arg(quality.value("missingEventSeqs").toLongLong())
                       .arg(quality.value("cobsErrors").toLongLong())
                       .arg(quality.value("crcErrors").toLongLong());
    } else {
        summary += QStringLiteral("\n缺少 rx.bin，仅统计 CSV 数据。");
    }
    const QString path = folder.filePath(QStringLiteral("quality_report.json"));
    return {{"ok", true}, {"message", QStringLiteral("质量报告已保存至\n%1").arg(path)},
            {"summary", summary}};
}

void AppController::closeReplay()
{
    m_playbackPath.clear();
    QMetaObject::invokeMethod(m_player, [p = m_player] { p->close(); }, Qt::QueuedConnection);
}

void AppController::play(bool enabled)
{
    m_replayCatalog->resetQualityBaselines();
    QMetaObject::invokeMethod(m_player, [p = m_player, enabled] { p->setPlaying(enabled); },
                              Qt::QueuedConnection);
}

void AppController::seek(double milliseconds)
{
    if (!std::isfinite(milliseconds) || !m_replay.value("ready").toBool())
        return;
    const double end = m_replay.value("durationMs").toDouble();
    const auto us = qint64(std::llround(std::clamp(milliseconds, 0.0, end) * 1000.0));
    QMetaObject::invokeMethod(m_player, [p = m_player, us] { p->seek(us); }, Qt::QueuedConnection);
}

void AppController::speed(double factor)
{
    if (!std::isfinite(factor) || factor < 0.25 || factor > 4)
        return;
    m_speed = factor;
    m_replay.insert("speed", factor);
    emit replayChanged();
    QMetaObject::invokeMethod(m_player, [p = m_player, factor] { p->setSpeed(factor); },
                              Qt::QueuedConnection);
}
