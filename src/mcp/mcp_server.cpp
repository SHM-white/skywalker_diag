#include "mcp_server.h"

#include "model/quality_report.h"
#include "ui/app_controller.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <memory>

namespace {
constexpr int MaxHeaders = 16 * 1024;
constexpr int MaxBody = 256 * 1024;
const QByteArray DefaultVersion("2025-03-26");

QByteArray version(const QByteArray &requested)
{
    return requested == "2025-06-18" || requested == "2024-11-05" ? requested : DefaultVersion;
}

QByteArray compact(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QByteArray statusLine(int status)
{
    switch (status) {
    case 200: return "200 OK";
    case 202: return "202 Accepted";
    case 204: return "204 No Content";
    case 403: return "403 Forbidden";
    case 404: return "404 Not Found";
    case 405: return "405 Method Not Allowed";
    case 413: return "413 Payload Too Large";
    case 431: return "431 Request Header Fields Too Large";
    default: return "400 Bad Request";
    }
}

bool localHeaders(const QHash<QByteArray, QByteArray> &headers)
{
    static const QRegularExpression host(
        R"(\A(?:127\.0\.0\.1|localhost|\[::1\])(?::[0-9]+)?\z)", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression origin(
        R"(\Ahttp://(?:127\.0\.0\.1|localhost|\[::1\])(?::[0-9]+)?(?:/.*)?\z)",
        QRegularExpression::CaseInsensitiveOption);
    return (!headers.contains("host") || host.match(QString::fromLatin1(headers.value("host"))).hasMatch())
        && (!headers.contains("origin") || origin.match(QString::fromLatin1(headers.value("origin"))).hasMatch());
}

int parseSize(const QByteArray &text, int base, int limit, int &out)
{
    if (text.isEmpty())
        return 400;
    out = 0;
    for (char c : text.toLower()) {
        const int digit = (c >= '0' && c <= '9') ? c - '0' :
                          (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (digit < 0 || digit >= base)
            return 400;
        out = out * base + digit;
        if (out > limit)
            return 413;
    }
    return 0;
}
} // namespace

McpServer::McpServer(AppController *controller, QObject *parent)
    : QObject(parent), m_controller(controller)
{
    connect(&m_server, &QTcpServer::newConnection, this, &McpServer::acceptConnections);
}

McpServer::~McpServer()
{
    stop();
}

bool McpServer::start(quint16 port)
{
    if (isRunning() && port == m_port)
        return true;
    stop();
    const bool ok = port >= 1024 && m_server.listen(QHostAddress::LocalHost, port);
    m_port = ok ? port : 0;
    m_status = ok ? QStringLiteral("监听中") : QStringLiteral("监听失败 · ") + m_server.errorString();
    emit stateChanged();
    return ok;
}

void McpServer::stop()
{
    m_server.close();
    const auto sockets = m_connections.keys();
    for (auto *socket : sockets) {
        socket->abort();
        socket->deleteLater();
    }
    m_connections.clear();
    m_sessions.clear();
    m_sessionOrder.clear();
    m_port = 0;
    m_status = QStringLiteral("未启用");
    emit stateChanged();
}

bool McpServer::isRunning() const
{
    return m_server.isListening();
}

QString McpServer::url() const
{
    return QStringLiteral("http://127.0.0.1:%1/mcp").arg(m_port ? m_port : m_controller->mcpPort());
}

void McpServer::acceptConnections()
{
    while (auto *socket = m_server.nextPendingConnection()) {
        socket->setReadBufferSize(MaxBody + MaxHeaders);
        auto *idle = new QTimer(socket);
        idle->setSingleShot(true);
        idle->start(30000);
        m_connections[socket].idle = idle;
        connect(idle, &QTimer::timeout, socket, &QTcpSocket::abort);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_connections.remove(socket);
            socket->deleteLater();
        });
        connect(socket, &QObject::destroyed, this, [this, socket] { m_connections.remove(socket); });
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { receive(socket); });
        if (socket->bytesAvailable())
            receive(socket);
    }
}

void McpServer::receive(QTcpSocket *socket)
{
    auto it = m_connections.find(socket);
    if (it == m_connections.end() || it->pending)
        return;
    it->idle->start();
    auto &r = it->request;
    const auto reject = [&](int status) {
        r.close = true;
        respond(socket, status);
    };
    for (;;) {
        if (r.phase == Request::Fixed || r.phase == Request::ChunkData) {
            const bool chunk = r.phase == Request::ChunkData;
            if (socket->bytesAvailable() < r.length + (chunk ? 2 : 0))
                return;
            r.body += socket->read(r.length);
            if (!chunk)
                break;
            if (socket->read(2) != "\r\n")
                return reject(400);
            r.phase = Request::ChunkSize;
            continue;
        }

        const bool sizeLine = r.phase == Request::ChunkSize;
        const int remaining = sizeLine ? MaxHeaders : MaxHeaders - r.headerBytes;
        if (remaining < 2)
            return reject(431);
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() >= remaining)
                reject(431);
            return;
        }
        auto line = socket->readLine(remaining + 1);
        if (line.size() > remaining || !line.endsWith('\n'))
            return reject(431);
        if (!line.endsWith("\r\n") || line.contains('\0'))
            return reject(400);
        if (!sizeLine)
            r.headerBytes += int(line.size());
        line.chop(2);
        if (sizeLine) {
            const int error = parseSize(line.split(';').first().trimmed(), 16,
                                        MaxBody - int(r.body.size()), r.length);
            if (error)
                return reject(error);
            r.phase = r.length ? Request::ChunkData : Request::Trailers;
            continue;
        }
        if (r.phase == Request::Trailers) {
            if (line.isEmpty())
                break;
            const auto field = line.left(line.indexOf(':')).trimmed().toLower();
            if (field == "origin" || field == "host")
                return reject(403);
            continue;
        }
        if (r.method.isEmpty()) {
            const auto parts = line.split(' ');
            if (parts.size() != 3 || parts[0].isEmpty()
                || (parts[2] != "HTTP/1.1" && parts[2] != "HTTP/1.0"))
                return reject(400);
            if (parts[2] == "HTTP/1.0")
                r.close = true;
            r.method = parts[0];
            r.path = parts[1];
            continue;
        }
        if (!line.isEmpty()) {
            const auto colon = line.indexOf(':');
            const auto key = line.left(colon).toLower();
            if (colon <= 0 || key != key.trimmed())
                return reject(400);
            if (r.headers.contains(key)) {
                if (key == "host" || key == "origin")
                    return reject(403);
                if (key == "content-length" || key == "transfer-encoding" || key == "mcp-session-id")
                    return reject(400);
            }
            r.headers.insert(key, line.mid(colon + 1).trimmed());
            continue;
        }

        if (!localHeaders(r.headers))
            return reject(403);
        for (const auto &option : r.headers.value("connection").toLower().split(','))
            if (option.trimmed() == "close")
                r.close = true;
        if (r.headers.contains("transfer-encoding")) {
            if (r.headers.contains("content-length") || r.headers.value("transfer-encoding").toLower() != "chunked")
                return reject(400);
            r.phase = Request::ChunkSize;
        } else {
            const int error = parseSize(r.headers.value("content-length", "0"), 10, MaxBody, r.length);
            if (error)
                return reject(error);
            r.phase = Request::Fixed;
        }
        if (r.headers.value("expect").toLower() == "100-continue")
            socket->write("HTTP/1.1 100 Continue\r\n\r\n");
    }
    it->pending = true;
    dispatch(socket, r);
}

void McpServer::respond(QTcpSocket *socket, int status, const QByteArray &body)
{
    auto it = m_connections.find(socket);
    if (it == m_connections.end())
        return;
    const auto &r = it->request;
    QByteArray headers = "HTTP/1.1 " + statusLine(status) + "\r\n";
    if (!body.isEmpty() || (status != 202 && status != 204))
        headers += "Content-Type: application/json; charset=utf-8\r\n";
    if (status != 204)
        headers += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    headers += "MCP-Protocol-Version: " + r.protocol + "\r\n";
    if (!r.session.isEmpty())
        headers += "Mcp-Session-Id: " + r.session + "\r\n";
    if (status == 204 || status == 405)
        headers += "Allow: POST, DELETE, OPTIONS\r\n";
    headers += r.close ? "Connection: close\r\n\r\n" : "Connection: keep-alive\r\n\r\n";
    socket->write(headers);
    if (!body.isEmpty())
        socket->write(body);
    if (r.close) {
        it->pending = true;
        socket->disconnectFromHost();
        return;
    }
    it->request = Request{};
    it->pending = false;
    it->idle->start();
    // A pipelined request may already be buffered, including during an async call.
    if (socket->bytesAvailable())
        QTimer::singleShot(0, socket, [this, socket] { receive(socket); });
}

void McpServer::result(QTcpSocket *socket, const QJsonObject &value)
{
    respond(socket, 200, compact({{"jsonrpc", "2.0"}, {"id", m_connections[socket].request.id},
                                  {"result", value}}));
}

void McpServer::rpcError(QTcpSocket *socket, int code, const QString &message, int status)
{
    const QJsonObject error{{"code", code}, {"message", message}};
    respond(socket, status, compact({{"jsonrpc", "2.0"}, {"id", m_connections[socket].request.id},
                                     {"error", error}}));
}

void McpServer::toolResult(QTcpSocket *socket, const QJsonObject &value, bool error)
{
    const QJsonObject text{{"type", "text"}, {"text", QString::fromUtf8(compact(value))}};
    result(socket, {{"content", QJsonArray{text}}, {"isError", error}});
}

namespace {
QJsonObject objectSchema(const QJsonObject &properties, const QJsonArray &required = {})
{
    return {{"type", "object"}, {"properties", properties}, {"required", required},
            {"additionalProperties", false}};
}

QJsonObject choices(const QJsonArray &values)
{
    return {{"type", "string"}, {"enum", values}};
}

QJsonArray toolDefinitions()
{
    const QJsonObject text{{"type", "string"}}, flag{{"type", "boolean"}}, number{{"type", "number"}};
    const auto target = choices({"live", "replay"});
    QJsonArray tools;
    const auto add = [&](const QString &name, const QString &description, bool readOnly,
                         const QJsonObject &properties = {}, const QJsonArray &required = {}) {
        const QJsonObject hints{{"readOnlyHint", readOnly}, {"destructiveHint", !readOnly},
                                {"idempotentHint", readOnly || name == "set_subscriptions"}};
        tools.append(QJsonObject{{"name", name}, {"description", description},
                                 {"inputSchema", objectSchema(properties, required)}, {"annotations", hints}});
    };
    add("get_status", "Inspect the shared connection, device, statistics, recording, replay and MCP settings.", true);
    add("get_connection_summary", "Return a compact summary of connection state, active source, port, and link quality counters.", true, {});
    add("get_recording_status", "Read the current recording state, row and byte counts, duration, directory, and quality.", true, {});
    add("get_qos_summary", "Read live connection quality, packet and frame rates, drops, and CRC and COBS error counts.", true);
    add("get_motor_status", "Read all 14 motor feedback states. Missing or stale data is unknown.", true);
    add("get_motor_summary", "Aggregate online, offline, and unknown motor counts and list non-online motor names.", true);
    add("list_channels", "List live or replay channels and their latest samples. Filter by name or unit.", true,
        {{"target", target}, {"filter", text}, {"activeOnly", flag}});
    add("get_channel_summary", "Count total and active live or replay channels and group channels by unit.", true,
        {{"target", target}});
    add("get_channel_samples", "Window statistics and [seconds, value] samples. Defaults to 16 active channels, "
        "5 seconds and 200 points. Set maxPoints to 0 for statistics only.", true,
        {{"channels", QJsonObject{{"type", "array"}, {"items", text}}}, {"target", target},
         {"windowSec", number}, {"maxPoints", number}});
    add("get_channel_stats", "Read count, min, max, mean and latest for finite samples in one channel or all "
        "cached or active channels. The window defaults to 5 seconds.", true,
        {{"channel", text}, {"target", target}, {"windowSec", number}});
    add("list_parameters", "Inspect cached typed parameters, limits and pending GUI edits.", true, {{"filter", text}});
    add("get_parameter_diff", "List pending GUI edits with current values and edited inputs.", true);
    add("read_parameters", "Refresh parameter values from the connected SirinLink device.", true);
    add("list_recordings", "List recording sessions, CSV paths and metadata, newest first.", true);
    add("get_recording_summary", "Get the recording state, total session count and newest recording with metadata.", true);
    add("get_recording_quality", "Analyze recording quality by SL2_ session name or absolute CSV path. "
        "Omit name to use the loaded replay or the newest recording.", true, {{"name", text}});
    add("get_replay_status", "Read whether a replay is loaded, its file path, playing or paused state, "
        "position, duration and speed.", true);
    add("get_replay_summary", "Return a compact summary of replay load state, playback status, path, "
        "position, duration and speed.", true);
    add("get_journal", "Read up to 60 recent session messages, newest first.", true, {{"limit", number}});
    add("get_journal_summary", "Read the retained message count and latest journal entry. "
        "The journal stores no severity, so byLevel is empty.", true);
    add("list_presets", "List saved view and subscription presets.", true);
    add("get_preset_summary", "Count saved view and subscription presets and list their names.", true);
    add("connection_control", "Refresh serial ports, connect to a source or disconnect the GUI.", false,
        {{"action", choices({"refresh_ports", "connect", "disconnect"})},
         {"source", choices({"mock", "serial", "udp"})}, {"port", text},
         {"baud", QJsonObject{{"type", "integer"}, {"enum", QJsonArray{115200, 921600}}}},
         {"udpPort", QJsonObject{{"type", "integer"}, {"minimum", 1024}, {"maximum", 65535}}}}, {"action"});
    const auto subscription = objectSchema({{"name", text}, {"hz", number}}, {"name"});
    add("set_subscriptions", "Update subscriptions. Omit hz to use the desired rate, use 0 to deselect. "
        "replace clears previous selections. cancelAll cancels user subscriptions.", false,
        {{"channels", QJsonObject{{"type", "array"}, {"items", subscription}}},
         {"cancelAll", flag}, {"replace", flag}});
    const QJsonObject scalar{{"type", QJsonArray{"number", "string", "boolean"}}};
    const QJsonObject values{{"type", "object"}, {"additionalProperties", scalar},
                             {"minProperties", 1}, {"maxProperties", sl::MaxWriteItems}};
    add("write_parameters", "Write a validated batch. Changing diag.mode away from 3 disconnects SirinLink "
        "and requires allowModeChange.", false, {{"values", values}, {"allowModeChange", flag}}, {"values"});
    add("recording_control", "Start or stop a recording. Zero limits are unlimited.", false,
        {{"action", choices({"start", "stop"})}, {"maxMinutes", number}, {"maxMiB", number}}, {"action"});
    add("replay_control", "Load an absolute CSV path or SL2_ session name, close, play, pause, seek or set speed.", false,
        {{"action", choices({"load", "close", "play", "pause", "seek", "speed"})},
         {"path", text}, {"positionMs", number}, {"factor", number}}, {"action"});
    add("diagnostics_control", "Echo up to 478 UTF-8 bytes, reset device QoS, apply a preset or change the view.", false,
        {{"action", choices({"echo", "reset_qos", "apply_preset", "set_view"})}, {"message", text},
         {"preset", text}, {"page", number}, {"seconds", number}, {"stacked", flag}}, {"action"});
    return tools;
}

const QJsonArray Tools = toolDefinitions();
const QMap<QString, QString> Resources{
    {"skywalker://status", "get_status"}, {"skywalker://motors", "get_motor_status"},
    {"skywalker://connection/summary", "get_connection_summary"},
    {"skywalker://recording/status", "get_recording_status"},
    {"skywalker://motors/summary", "get_motor_summary"},
    {"skywalker://channels", "list_channels"}, {"skywalker://channels/summary", "get_channel_summary"},
    {"skywalker://parameters", "list_parameters"},
    {"skywalker://parameters/diff", "get_parameter_diff"},
    {"skywalker://journal", "get_journal"}, {"skywalker://qos", "get_qos_summary"},
    {"skywalker://journal/summary", "get_journal_summary"},
    {"skywalker://recordings/summary", "get_recording_summary"},
    {"skywalker://recording/quality", "get_recording_quality"}, {"skywalker://presets", "list_presets"},
    {"skywalker://presets/summary", "get_preset_summary"},
    {"skywalker://replay", "get_replay_status"},
    {"skywalker://replay/summary", "get_replay_summary"}
};

QString resolveQualityRecording(AppController *c, const QJsonObject &args, QString &target);
} // namespace

void McpServer::dispatch(QTcpSocket *socket, Request &r)
{
    if (r.path == "/health" && r.method == "GET")
        return respond(socket, 200, compact({{"ok", true}, {"server", "skywalker-diag"},
                                             {"version", "2.0.0"}, {"allowWrite", m_controller->mcpAllowWrite()}}));
    if (r.path != "/mcp" && r.path != "/mcp/")
        return respond(socket, 404);
    if (r.method == "OPTIONS")
        return respond(socket, 204);
    const auto session = r.headers.value("mcp-session-id");
    r.protocol = m_sessions.value(session, version(r.headers.value("mcp-protocol-version")));
    if (r.method == "DELETE") {
        if (!m_sessions.remove(session))
            return respond(socket, 404);
        m_sessionOrder.removeOne(session);
        return respond(socket, 200, compact({{"closed", true}}));
    }
    if (r.method != "POST")
        return respond(socket, 405);

    const auto document = QJsonDocument::fromJson(r.body);
    if (document.isNull()) {
        // QJsonDocument only accepts arrays and objects. Valid JSON scalars are invalid RPC requests.
        const auto wrapped = QJsonDocument::fromJson("[" + r.body + "]").array();
        if (wrapped.size() != 1)
            return rpcError(socket, -32700, "Parse error", 400);
    }
    const auto request = document.object();
    if (request.value("jsonrpc") != "2.0" || !request.value("method").isString())
        return rpcError(socket, -32600, "Invalid Request", 400);
    ++m_requestCount;
    emit stateChanged();
    const auto method = request.value("method").toString();
    if (request.contains("params") && !request.value("params").isObject() && !request.value("params").isNull())
        return rpcError(socket, -32602, "Params must be an object");
    const auto params = request.value("params").toObject();
    if (method == "initialize" && request.contains("id")) {
        r.protocol = version(params.value("protocolVersion").toString().toLatin1());
        r.session = QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1();
        if (m_sessionOrder.size() >= 64)
            m_sessions.remove(m_sessionOrder.takeFirst());
        m_sessions.insert(r.session, r.protocol);
        m_sessionOrder.append(r.session);
    } else if (r.headers.contains("mcp-session-id")) {
        if (!m_sessions.contains(session))
            return respond(socket, 404, compact({{"error", "Unknown MCP session"}}));
        r.session = session;
    }
    if (!request.contains("id"))
        return respond(socket, 202);
    r.id = request.value("id");
    if (method == "initialize") {
        const QJsonObject capabilities{
            {"tools", QJsonObject{{"listChanged", false}}},
            {"resources", QJsonObject{{"subscribe", false}, {"listChanged", false}}}
        };
        return result(socket, {
            {"protocolVersion", QString::fromLatin1(r.protocol)}, {"capabilities", capabilities},
            {"serverInfo", QJsonObject{{"name", "skywalker-diag"}, {"version", "2.0.0"}}},
            {"instructions", "Inspect shared live or replay telemetry, motor feedback, parameters, recordings "
                             "and logs. Connection, subscription, recording, replay, diagnostic controls and "
                             "parameter writes require allowWrite in the GUI. UDP telemetry is read-only."}
        });
    }
    if (method == "ping")
        return result(socket, {});
    if (method == "tools/list")
        return result(socket, {{"tools", Tools}});
    if (method == "tools/call")
        return callTool(socket, params);
    if (method == "resources/list") {
        QJsonArray resources;
        for (auto it = Resources.cbegin(); it != Resources.cend(); ++it)
            resources.append(QJsonObject{{"uri", it.key()}, {"name", it.key().mid(12)},
                                         {"mimeType", "application/json"}});
        return result(socket, {{"resources", resources}});
    }
    if (method == "resources/read") {
        const auto uri = params.value("uri").toString();
        if (!Resources.contains(uri))
            return rpcError(socket, -32602, "Unknown resource URI");
        const QJsonObject content{{"uri", uri}, {"mimeType", "application/json"},
                                  {"text", QString::fromUtf8(compact(snapshot(Resources.value(uri))))}};
        return result(socket, {{"contents", QJsonArray{content}}});
    }
    rpcError(socket, -32601, "Method not found");
}

namespace {
QJsonObject connectionStatus(AppController *c)
{
    const auto view = QJsonObject::fromVariantMap(c->view());
    return {{"phase", c->phase()}, {"detail", c->detail()}, {"endpoint", c->endpoint()},
            {"source", view.value("source")}, {"port", view.value("port")}, {"baud", view.value("baud")},
            {"udpPort", view.value("udpPort")}, {"online", c->online()},
            {"connectedOrTrying", c->connectedOrTrying()}, {"readOnlySource", c->readOnlySource()},
            {"reconnects", c->reconnects()}, {"ratesBusy", c->ratesBusy()}, {"paramsBusy", c->paramsBusy()},
            {"paramResult", c->paramResult()}, {"paramError", c->paramError()},
            {"serialAvailable", c->serialAvailable()}, {"ports", QJsonArray::fromStringList(c->ports())}};
}

QJsonObject motorStatus(AppController *c)
{
    static const char *const names[] = {
        "FL Steer", "FR Steer", "RL Steer", "RR Steer", "FL Drive", "FR Drive", "RL Drive", "RR Drive",
        "Big Yaw", "Small Yaw", "Pitch", "Left Feeder Roller", "Right Feeder Roller", "Rotary Indexer"
    };
    static const char *const channels[] = {
        "swerve.steer0_angle", "swerve.steer1_angle", "swerve.steer2_angle", "swerve.steer3_angle",
        "swerve.drive0_vel", "swerve.drive1_vel", "swerve.drive2_vel", "swerve.drive3_vel",
        "motor.bigyaw_torque", "motor.yaw_vel", "motor.pitch_vel",
        "shooter.fric_l_vel", "shooter.fric_r_vel", "shooter.dial_vel"
    };
    const auto states = c->chassisStatus();
    QJsonArray motors;
    for (int i = 0; i < 14; ++i) {
        const int code = states.value(i).toInt();
        motors.append(QJsonObject{{"slot", i}, {"name", names[i]}, {"channel", channels[i]},
                                  {"subscribed", c->hasSubscribedMotorChannel(i)}, {"stateCode", code},
                                  {"state", code == 1 ? "online" : code == 2 ? "invalid" : "unknown"}});
    }
    return {{"online", c->online()}, {"chassisVisible", c->chassisVisible()},
            {"usingPackedStatus", c->hasPackedMotorStatus()}, {"motors", motors}};
}

QJsonObject ratesSummary(const CatalogModel *catalog)
{
    return {{"activeCount", catalog->activeCount()}, {"activeRate", catalog->activeRate()},
            {"totalRate", catalog->totalRate()}, {"minimumBitRate", catalog->minimumBitRate()}};
}

QJsonObject listChannels(const CatalogModel *catalog, const QString &target, const QJsonObject &args)
{
    const auto terms = args.value("filter").toString().simplified().split(' ', Qt::SkipEmptyParts);
    const bool activeOnly = args.value("activeOnly").toBool();
    QJsonArray channels;
    for (int row = 0; row < catalog->rowCountValue(); ++row) {
        const auto &trace = catalog->trace(row);
        const auto &ch = trace.channel;
        if ((activeOnly && !trace.active) || !std::all_of(terms.cbegin(), terms.cend(), [&](const QString &term) {
                return ch.name.contains(term, Qt::CaseInsensitive) || ch.unit.contains(term, Qt::CaseInsensitive);
            }))
            continue;
        const auto &sample = trace.latest;
        const bool valid = trace.present && sample.valid;
        const auto index = catalog->index(row);
        channels.append(QJsonObject{
            {"row", row}, {"index", ch.index}, {"name", ch.name}, {"unit", ch.unit},
            {"type", sl::typeText(ch.type)}, {"maxHz", ch.maxHz}, {"selected", trace.style.selected},
            {"desiredHz", trace.style.rate}, {"active", trace.active},
            {"activeHz", int(ch.currentHz)},
            {"visible", trace.style.visible}, {"hasSample", trace.present}, {"valid", valid},
            {"value", valid ? QJsonValue(sample.value) : QJsonValue()},
            {"valueText", catalog->data(index, CatalogModel::ValueRole).toString()},
            {"sequence", qint64(sample.sequence)}, {"sampleTimeUs", qint64(sample.sampleUs)},
            {"elapsedUs", sample.elapsedUs}, {"historyCount", trace.history.count()}
        });
    }
    auto summary = ratesSummary(catalog);
    summary.insert("target", target);
    summary.insert("count", int(channels.size()));
    summary.insert("selectedCount", catalog->selectedCount());
    summary.insert("pendingChanges", catalog->pendingChanges());
    summary.insert("rateError", catalog->rateError());
    summary.insert("nowUs", catalog->nowUs());
    summary.insert("channels", channels);
    return summary;
}

QHash<QString, int> channelRows(const CatalogModel *catalog)
{
    QHash<QString, int> rows;
    for (int i = 0; i < catalog->rowCountValue(); ++i)
        rows.insert(catalog->trace(i).channel.name, i);
    return rows;
}

QJsonObject sampleSeries(const Trace &trace, qint64 startUs, int maxPoints, bool statsOnly)
{
    const auto &history = trace.history;
    const int begin = history.lowerBound(startUs);
    const int total = history.count() - begin;
    int valid = 0, gaps = 0;
    double first = 0, last = 0, low = 0, high = 0, mean = 0, m2 = 0;
    qint64 firstUs = 0, lastUs = 0;
    for (int i = begin; i < history.count(); ++i) {
        const auto &point = history.at(i);
        if (i > 0 && point.gap)
            ++gaps;
        if (!std::isfinite(point.value))
            continue;
        if (!valid) {
            firstUs = point.timeUs;
            first = low = high = point.value;
        }
        lastUs = point.timeUs;
        last = point.value;
        low = std::min(low, last);
        high = std::max(high, last);
        const double diff = last - mean;
        mean += diff / ++valid;
        m2 += diff * (last - mean);
    }
    const auto stat = [valid](double value) { return valid ? QJsonValue(value) : QJsonValue(); };
    if (statsOnly) {
        return {{"name", trace.channel.name}, {"unit", trace.channel.unit}, {"index", trace.channel.index},
                {"count", valid}, {"min", stat(low)}, {"max", stat(high)}, {"mean", stat(mean)},
                {"latest", stat(last)}};
    }
    QJsonObject series{
        {"name", trace.channel.name}, {"unit", trace.channel.unit}, {"index", trace.channel.index},
        {"totalPoints", total}, {"validPoints", valid}, {"gapCount", gaps},
        {"min", stat(low)}, {"max", stat(high)}, {"mean", stat(mean)},
        {"stdDev", stat(valid ? std::sqrt(std::max(0.0, m2 / valid)) : 0)},
        {"first", stat(first)}, {"last", stat(last)}, {"delta", stat(last - first)},
        {"durationSec", stat((lastUs - firstUs) / 1e6)}
    };
    if (maxPoints > 0) {
        QJsonArray samples;
        const int count = std::min(total, maxPoints);
        for (int i = 0; i < count; ++i) {
            const int offset = count == 1 ? total - 1 : int(std::llround(double(i) * (total - 1) / (count - 1)));
            const auto &point = history.at(begin + offset);
            samples.append(QJsonArray{(point.timeUs - startUs) / 1e6,
                                      std::isfinite(point.value) ? QJsonValue(point.value) : QJsonValue()});
        }
        series.insert("samples", samples);
    }
    return series;
}

QJsonObject channelSamples(const CatalogModel *catalog, const QString &target, const QJsonObject &args, bool statsOnly)
{
    const double window = std::clamp(args.value("windowSec").toDouble(5.0), 0.1, 60.0);
    const int maxPoints = int(std::clamp(args.value("maxPoints").toDouble(200), 0.0, 1000.0));
    const auto now = catalog->nowUs();
    const auto start = now - qint64(std::llround(window * 1e6));
    auto requested = args.value("channels").toArray();
    if (statsOnly && args.contains("channel"))
        requested.append(args.value("channel"));
    QList<int> selected;
    QJsonArray missing;
    if (requested.isEmpty() && statsOnly) {
        for (int row = 0; row < catalog->rowCountValue(); ++row) {
            const auto &trace = catalog->trace(row);
            if (trace.active || trace.history.count() > 0)
                selected.append(row);
        }
    } else if (requested.isEmpty()) {
        selected = catalog->activeRows().mid(0, 16);
    } else {
        auto rows = channelRows(catalog);
        QSet<QString> seen;
        for (const auto &item : requested) {
            const auto name = item.toString();
            if (seen.contains(name))
                continue;
            seen.insert(name);
            if (rows.contains(name))
                selected.append(rows.value(name));
            else
                missing.append(name);
        }
    }
    QJsonArray series;
    for (int row : selected)
        series.append(sampleSeries(catalog->trace(row), start, maxPoints, statsOnly));
    return {{"target", target}, {"nowUs", now}, {"windowSec", window}, {"series", series}, {"missing", missing}};
}

QJsonArray parameterList(const ParameterModel *model, const QString &filter = {})
{
    QJsonArray parameters;
    for (int row = 0; row < model->count(); ++row) {
        const auto e = model->entry(row);
        const auto &p = e.parameter;
        if (!p.name.contains(filter, Qt::CaseInsensitive))
            continue;
        parameters.append(QJsonObject{
            {"row", row}, {"index", p.index}, {"name", p.name},
            {"stableId", e.hasStableId ? QJsonValue(sl::hex32(e.stableId)) : QJsonValue()},
            {"type", sl::typeText(p.type)}, {"registered", p.registered}, {"loaded", e.loaded},
            {"writable", p.registered && e.loaded}, {"current", e.loaded ? QJsonValue(e.current) : QJsonValue()},
            {"currentText", e.loaded ? sl::numberText(p.type, e.current) : QStringLiteral("—")},
            {"minimum", p.minimum}, {"maximum", p.maximum}, {"defaultValue", p.initial},
            {"dirty", e.dirty}, {"input", e.input}, {"problem", e.problem}
        });
    }
    return parameters;
}

QFileInfoList recordingSessions(const QString &directory)
{
    return QDir(directory).entryInfoList(
        {"SL2_*"}, QDir::Dirs | QDir::NoSymLinks, QDir::Name | QDir::Reversed);
}

QJsonObject listRecordings(AppController *c)
{
    const auto directory = c->view().value("recordDirectory").toString();
    const auto sessions = recordingSessions(directory);
    QJsonArray recordings;
    for (const auto &session : sessions) {
        const QDir dir(session.absoluteFilePath());
        QFile file(dir.filePath("metadata.json"));
        QJsonValue metadata;
        const QFileInfo info(file);
        if (info.isFile() && !info.isSymLink() && info.size() <= MaxBody && file.open(QIODevice::ReadOnly)) {
            const auto bytes = file.read(MaxBody + 1);
            if (bytes.size() <= MaxBody) {
                const auto doc = QJsonDocument::fromJson(bytes);
                if (doc.isObject())
                    metadata = doc.object();
            }
        }
        recordings.append(QJsonObject{{"name", session.fileName()}, {"directory", dir.absolutePath()},
                                      {"csvPath", dir.filePath("telemetry.csv")}, {"metadata", metadata}});
    }
    return {{"recordDirectory", directory}, {"recording", QJsonObject::fromVariantMap(c->recording())},
            {"recordings", recordings}};
}
} // namespace

QJsonObject McpServer::snapshot(const QString &tool, const QJsonObject &args) const
{
    auto *c = m_controller;
    if (tool == "get_recording_quality") {
        QString target;
        const auto error = resolveQualityRecording(c, args, target);
        if (!error.isEmpty())
            return {{"ok", false}, {"message", error}};
        return recording::analyzeRecording(target);
    }
    if (tool == "get_replay_status" || tool == "get_replay_summary") {
        auto replay = QJsonObject::fromVariantMap(c->replay());
        const bool loaded = replay.value("ready").toBool();
        const bool playing = replay.value("playing").toBool();
        if (loaded && !replay.contains("path"))
            replay.insert("path", replay.value("csvPath"));
        if (tool == "get_replay_summary") {
            const auto path = replay.value("path").toString();
            return {{"loaded", loaded}, {"playing", playing}, {"paused", loaded && !playing},
                    {"path", path}, {"positionMs", replay.value("positionMs")},
                    {"durationMs", replay.value("durationMs")}, {"speed", replay.value("speed")}};
        }
        replay.insert("loaded", loaded);
        replay.insert("paused", loaded && !playing);
        return replay;
    }
    if (tool == "get_connection_summary") {
        const auto status = connectionStatus(c);
        QJsonObject summary;
        for (const auto key : {"phase", "online", "connectedOrTrying", "source", "port", "udpPort"})
            summary.insert(key, status.value(key));

        const auto stats = QJsonObject::fromVariantMap(c->stats());
        for (const auto key : {"rxErrors", "uartTxErrors", "txDrops", "txQueueDrops", "displayDrops", "crc", "cobs"}) {
            const auto value = stats.value(key);
            if (value.isDouble())
                summary.insert(key, value);
        }
        return summary;
    }
    if (tool == "get_recording_status")
        return QJsonObject::fromVariantMap(c->recording());
    if (tool == "get_status" || tool == "get_qos_summary") {
        auto status = connectionStatus(c);
        status.insert("stats", QJsonObject::fromVariantMap(c->stats()));
        if (tool == "get_qos_summary")
            return status;

        const auto view = QJsonObject::fromVariantMap(c->view());
        status.insert("device", QJsonObject::fromVariantMap(c->device()));
        status.insert("recording", QJsonObject::fromVariantMap(c->recording()));
        status.insert("replay", QJsonObject::fromVariantMap(c->replay()));
        status.insert("view", QJsonObject{{"page", view.value("page")}, {"seconds", view.value("seconds")},
                                         {"stacked", view.value("stacked")}, {"recordDirectory", view.value("recordDirectory")}});
        status.insert("mcp", QJsonObject{{"port", port()}, {"allowWrite", c->mcpAllowWrite()}, {"requests", requestCount()}});
        return status;
    }
    if (tool == "get_motor_status")
        return motorStatus(c);
    if (tool == "get_motor_summary") {
        const auto status = motorStatus(c);
        const auto motors = status.value("motors").toArray();
        int online = 0;
        QJsonArray offlineNames, unknownNames;
        for (const auto &value : motors) {
            const auto motor = value.toObject();
            const auto state = motor.value("state").toString();
            if (state == "online")
                ++online;
            else if (state == "invalid")
                offlineNames.append(motor.value("name"));
            else
                unknownNames.append(motor.value("name"));
        }
        return {{"connected", status.value("online")}, {"total", motors.size()}, {"online", online},
                {"offline", offlineNames.size()}, {"unknown", unknownNames.size()},
                {"offlineNames", offlineNames}, {"unknownNames", unknownNames},
                {"allOnline", !motors.isEmpty() && online == motors.size()}};
    }
    if (tool == "list_channels" || tool == "get_channel_samples" || tool == "get_channel_stats") {
        const auto target = args.value("target").toString("live");
        const auto *catalog = target == "replay" ? c->replayCatalog() : c->catalog();
        if (tool == "list_channels")
            return listChannels(catalog, target, args);
        return channelSamples(catalog, target, args, tool == "get_channel_stats");
    }
    if (tool == "get_channel_summary") {
        const auto listing = snapshot("list_channels", args);
        const auto channels = listing.value("channels").toArray();
        int active = 0;
        QJsonObject units;
        for (const auto &value : channels) {
            const auto channel = value.toObject();
            if (channel.value("active").toBool())
                ++active;
            const auto unit = channel.value("unit").toString();
            units.insert(unit, units.value(unit).toInt() + 1);
        }
        return {{"target", listing.value("target")}, {"total", int(channels.size())},
                {"active", active}, {"units", units}};
    }
    if (tool == "list_parameters") {
        const auto *model = c->parameters();
        const auto parameters = parameterList(model, args.value("filter").toString());
        return {{"online", c->online()}, {"readOnlySource", c->readOnlySource()},
                {"paramsBusy", c->paramsBusy()}, {"paramResult", c->paramResult()}, {"paramError", c->paramError()},
                {"count", int(parameters.size())}, {"dirtyCount", model->dirtyCount()}, {"canWrite", model->canWrite()},
                {"validation", model->validation()}, {"modeWarning", model->modeWarning()}, {"parameters", parameters}};
    }
    if (tool == "get_parameter_diff") {
        const auto parameters = snapshot("list_parameters").value("parameters").toArray();
        QJsonArray pending;
        for (const auto &value : parameters) {
            const auto parameter = value.toObject();
            if (parameter.value("modified").toBool(parameter.value("dirty").toBool()))
                pending.append(value);
        }
        return {{"dirtyCount", int(pending.size())}, {"parameters", pending}};
    }
    if (tool == "list_recordings")
        return listRecordings(c);
    if (tool == "get_recording_summary") {
        const auto listing = listRecordings(c);
        const auto recordings = listing.value("recordings").toArray();
        return {{"recordingState", listing.value("recording").toObject().value("state").toString()},
                {"totalRecordings", recordings.size()},
                {"newest", recordings.isEmpty() ? QJsonValue(QJsonValue::Null) : recordings.first()}};
    }
    if (tool == "get_journal" || tool == "get_journal_summary") {
        const auto journal = c->journal();
        if (tool == "get_journal_summary") {
            QJsonValue latest(QJsonValue::Null);
            if (!journal.isEmpty()) {
                // AppController::log stores "HH:mm:ss  <message>" without a severity field.
                const auto &entry = journal.first();
                latest = QJsonObject{{"time", entry.left(8)}, {"message", entry.mid(10)}};
            }
            return {{"total", int(journal.size())}, {"byLevel", QJsonObject{}}, {"latest", latest}};
        }
        const int limit = int(std::clamp(args.value("limit").toDouble(30), 1.0, 60.0));
        return {{"total", int(journal.size())}, {"entries", QJsonArray::fromStringList(journal.mid(0, limit))}};
    }
    const auto presets = c->presets();
    if (tool == "get_preset_summary") {
        QJsonArray names;
        for (const auto &preset : presets)
            names.append(preset.toMap().value("name").toString());
        return {{"count", int(presets.size())}, {"names", names}};
    }
    return {{"presets", QJsonArray::fromVariantList(presets)}};
}

void McpServer::awaitCompletion(QTcpSocket *socket, const QString &tool)
{
    const QPointer<QTcpSocket> guarded(socket);
    auto completed = std::make_shared<bool>(false);
    auto *timer = new QTimer(socket);
    timer->setSingleShot(true);
    const auto finish = [this, guarded, completed, timer, tool](bool ok, const QString &message, bool timedOut) {
        if (*completed)
            return;
        *completed = true;
        timer->stop();
        timer->deleteLater();
        if (!guarded || !m_connections.contains(guarded.data())
            || guarded->state() != QAbstractSocket::ConnectedState)
            return;
        QJsonObject reply;
        if (tool == "set_subscriptions") {
            reply = ratesSummary(m_controller->catalog());
        } else if (tool == "read_parameters") {
            const auto parameters = parameterList(m_controller->parameters());
            reply.insert("count", int(parameters.size()));
            reply.insert("parameters", parameters);
        } else {
            reply.insert("paramResult", m_controller->paramResult());
        }
        reply.insert("ok", ok);
        reply.insert("message", message);
        reply.insert("timedOut", timedOut);
        toolResult(guarded.data(), reply, !ok);
    };
    const auto signal = tool == "set_subscriptions" ? &AppController::ratesApplied : &AppController::parametersFinished;
    // The timer is a socket child and the receiver context, so teardown also disconnects the signal.
    const auto connection = connect(m_controller, signal, timer, [finish](bool ok, const QString &message) {
        finish(ok, message, false);
    }, Qt::SingleShotConnection);
    connect(timer, &QTimer::timeout, timer, [finish, connection] {
        QObject::disconnect(connection);
        finish(false, QStringLiteral("Device response timed out"), true);
    });
    timer->start(3000);
}

namespace {
QString invalidArgument(const QJsonObject &schema, const QJsonObject &args)
{
    const auto required = schema.value("required").toArray();
    for (const auto &key : required)
        if (!args.contains(key.toString()))
            return key.toString();
    const auto properties = schema.value("properties").toObject();
    for (auto it = args.begin(); it != args.end(); ++it) {
        const auto rule = properties.value(it.key()).toObject();
        const auto type = rule.value("type").toString();
        const auto value = it.value();
        if (rule.isEmpty() || (type == "string" && !value.isString())
            || (type == "boolean" && !value.isBool()) || (type == "object" && !value.isObject())
            || (type == "array" && !value.isArray())
            || ((type == "integer" || type == "number") && !value.isDouble())
            || (rule.contains("enum") && !rule.value("enum").toArray().contains(value)))
            return it.key();
        if (type == "array") {
            const auto itemRule = rule.value("items").toObject();
            const auto items = value.toArray();
            for (const auto &item : items) {
                if (itemRule.value("type") == "string" ? !item.isString()
                    : !item.isObject() || !invalidArgument(itemRule, item.toObject()).isNull())
                    return it.key();
            }
        }
    }
    return {};
}

QString applySubscriptions(AppController *c, const QJsonObject &args)
{
    if (args.value("cancelAll").toBool()) {
        c->cancelAll();
        return {};
    }
    const bool replace = args.value("replace").toBool();
    const auto channels = args.value("channels").toArray();
    if (!replace && channels.isEmpty())
        return "Specify channels, replace: true, or cancelAll: true";
    auto *catalog = c->catalog();
    const auto rows = channelRows(catalog);
    QMap<int, int> planned;
    if (!replace) {
        for (int row = 0; row < catalog->rowCountValue(); ++row) {
            const auto &trace = catalog->trace(row);
            if (trace.style.selected)
                planned.insert(row, trace.style.rate);
        }
    }
    QList<QPair<int, int>> changes;
    for (const auto &item : channels) {
        const auto entry = item.toObject();
        const auto name = entry.value("name").toString();
        const int row = rows.value(name, -1);
        if (row < 0)
            return "Unknown channel: " + name;
        const auto &trace = catalog->trace(row);
        const int hz = entry.contains("hz") ? entry.value("hz").toInt(-1) : trace.style.rate;
        if (hz < 0 || (hz > 0 && !sl::validRate(hz, trace.channel.maxHz)))
            return "Invalid rate for channel: " + name;
        if (hz > 0)
            planned.insert(row, hz);
        else
            planned.remove(row);
        changes.append(qMakePair(row, hz));
    }
    int plannedTotal = 0;
    for (auto it = planned.cbegin(); it != planned.cend(); ++it) {
        const auto &trace = catalog->trace(it.key());
        if (!sl::validRate(it.value(), trace.channel.maxHz))
            return "Invalid rate for channel: " + trace.channel.name;
        plannedTotal += it.value();
    }
    if (planned.size() > sl::MaxSubscriptionItems)
        return QStringLiteral("At most %1 channels may be subscribed").arg(sl::MaxSubscriptionItems);
    if (plannedTotal > sl::TotalRate)
        return QStringLiteral("Total subscription rate exceeds %1 samples/s").arg(sl::TotalRate);
    if (replace)
        catalog->preset(0);
    for (const auto &change : changes) {
        const auto [row, hz] = change;
        catalog->choose(row, hz > 0);
        if (hz > 0 && hz != catalog->trace(row).style.rate)
            catalog->changeRate(row, QString::number(hz));
    }
    if (!catalog->rateError().isEmpty())
        return catalog->rateError();
    c->applyRates();
    return {};
}

QString prepareParameters(ParameterModel *model, const QJsonObject &args)
{
    if (model->dirtyCount())
        return "Unsaved parameter edits exist in the UI; apply or revert them first.";
    const auto values = args.value("values").toObject();
    if (values.isEmpty() || values.size() > sl::MaxWriteItems)
        return QStringLiteral("Expected 1 to %1 parameter values").arg(sl::MaxWriteItems);
    QList<QPair<int, QString>> edits;
    for (auto it = values.begin(); it != values.end(); ++it) {
        const int row = model->findByName(it.key());
        if (row < 0)
            return "Unknown parameter: " + it.key();
        const auto entry = model->entry(row);
        const auto &p = entry.parameter;
        if (!p.registered || !entry.loaded)
            return "Parameter is not writable: " + it.key();
        const auto value = it.value();
        QString text;
        if (value.isBool())
            text = value.toBool() ? "1" : "0";
        else if (value.isDouble())
            text = QString::number(value.toDouble(), 'g', 12);
        else if (value.isString())
            text = value.toString().trimmed();
        double parsed = 0;
        if (text.isEmpty() || !sl::parseNumber(text, p.type, parsed) || !std::isfinite(parsed)
            || parsed < p.minimum || parsed > p.maximum)
            return "Invalid or out-of-range value for parameter: " + it.key();
        if (p.name == "diag.mode" && parsed != 3 && !args.value("allowModeChange").toBool())
            return "Changing diag.mode away from 3 disconnects SirinLink and requires allowModeChange: true.";
        edits.append(qMakePair(row, text));
    }
    for (const auto &edit : edits)
        model->edit(edit.first, edit.second);
    return {};
}

QString connectSource(AppController *c, const QJsonObject &args)
{
    if (c->connectedOrTrying())
        return "A connection is already open or in progress";
    const auto view = c->view();
    const auto source = args.value("source").toString(view.value("source").toString());
    const auto port = args.value("port").toString(view.value("port").toString());
    const int udpPort = args.contains("udpPort") ? args.value("udpPort").toInt() : view.value("udpPort").toInt();
    if (port.size() > 512 || port.contains(QChar::Null) || (args.contains("port") && port.trimmed().isEmpty()))
        return "Invalid serial port";
    if (source == "serial" && (!c->serialAvailable() || port.trimmed().isEmpty()))
        return "A supported serial port is required";
    if (udpPort < 1024 || udpPort > 65535)
        return "udpPort must be an integer from 1024 to 65535";
    if (args.contains("source"))
        c->setSource(source);
    if (args.contains("port"))
        c->setPort(port);
    if (args.contains("baud"))
        c->setBaud(args.value("baud").toInt());
    if (args.contains("udpPort"))
        c->setUdpPort(udpPort);
    c->connectDevice();
    if (!c->connectedOrTrying())
        return "Unable to open the requested connection";
    return {};
}

QString resolveRecordingPath(AppController *c, QString &path)
{
    if (path.contains(QChar::Null))
        return "Invalid CSV path";
    if (path.startsWith("SL2_") && !path.contains('/') && !path.contains('\\')) {
        const QDir root(c->view().value("recordDirectory").toString());
        const QFileInfo session(root.filePath(path));
        const QFileInfo csv(QDir(session.absoluteFilePath()).filePath("telemetry.csv"));
        if (session.isSymLink() || csv.isSymLink())
            return "Recording must be inside the recording directory";
        path = csv.absoluteFilePath();
    }
    path = QDir::cleanPath(path);
    const QFileInfo file(path);
    if (!file.isAbsolute() || path.startsWith(':') || !path.endsWith(".csv", Qt::CaseInsensitive)
        || !file.isFile() || !file.isReadable())
        return "Expected an existing absolute CSV path or SL2_ recording name";
    return {};
}

QString loadRecording(AppController *c, QString path)
{
    const auto error = resolveRecordingPath(c, path);
    if (!error.isEmpty())
        return error;
    const QFileInfo file(path);
    const auto recording = c->recording();
    const auto directory = recording.value("directory").toString();
    if (recording.value("state").toString() != "idle"
        && (directory.isEmpty() || file == QFileInfo(QDir(directory).filePath("telemetry.csv"))))
        return "Cannot replay a file while it is being recorded";
    c->loadReplay(QUrl::fromLocalFile(path));
    return {};
}

QString resolveQualityRecording(AppController *c, const QJsonObject &args, QString &target)
{
    target = args.value("name").toString();
    if (!args.contains("name")) {
        const auto replay = c->replay();
        if (replay.value("ready").toBool())
            target = replay.value("path", replay.value("csvPath")).toString();
        if (target.isEmpty()) {
            const auto sessions = recordingSessions(c->view().value("recordDirectory").toString());
            if (sessions.isEmpty())
                return "No replay is loaded and no recordings were found.";
            target = sessions.first().fileName();
        }
    }
    const auto error = resolveRecordingPath(c, target);
    if (!error.isEmpty())
        return "Recording not found or inaccessible. " + error;
    return {};
}
} // namespace

void McpServer::callTool(QTcpSocket *socket, const QJsonObject &params)
{
    const auto tool = params.value("name").toString();
    QJsonObject definition;
    for (const auto &entry : Tools) {
        if (entry.toObject().value("name") == tool) {
            definition = entry.toObject();
            break;
        }
    }
    if (definition.isEmpty())
        return rpcError(socket, -32602, "Unknown tool: " + tool);
    if (params.contains("arguments") && !params.value("arguments").isObject())
        return rpcError(socket, -32602, "Tool arguments must be an object");
    const auto args = params.value("arguments").toObject();
    const auto fail = [&](const QString &message) {
        toolResult(socket, {{"ok", false}, {"message", message}}, true);
    };
    auto *c = m_controller;
    const bool readOnly = definition.value("annotations").toObject().value("readOnlyHint").toBool();
    if (!readOnly && !c->mcpAllowWrite())
        return fail("MCP is read-only. Enable allowWrite in the GUI to use control and write tools.");
    const auto invalid = invalidArgument(definition.value("inputSchema").toObject(), args);
    if (!invalid.isNull())
        return fail("Invalid or missing argument: " + invalid);
    if (tool == "get_recording_quality") {
        QString target;
        const auto error = resolveQualityRecording(c, args, target);
        if (!error.isEmpty())
            return fail(error);
        const auto report = recording::analyzeRecording(target);
        const QJsonObject text{{"type", "text"}, {"text", QString::fromUtf8(compact(report))}};
        return result(socket, {{"content", QJsonArray{text}}, {"structuredContent", report}, {"isError", false}});
    }
    if (readOnly && tool != "read_parameters")
        return toolResult(socket, snapshot(tool, args));

    const auto action = args.value("action").toString();
    const bool requiresDevice = tool == "read_parameters" || tool == "write_parameters"
        || tool == "set_subscriptions" || (tool == "recording_control" && action == "start")
        || (tool == "diagnostics_control" && (action == "echo" || action == "reset_qos"));
    if (requiresDevice && (!c->online() || c->readOnlySource()))
        return fail("An online serial or mock SirinLink connection is required.");

    if (tool == "read_parameters" || tool == "write_parameters") {
        if (c->paramsBusy())
            return fail("A parameter request is already in progress.");
        if (tool == "read_parameters") {
            c->readParameters(true);
        } else {
            const auto error = prepareParameters(c->parameters(), args);
            if (!error.isEmpty())
                return fail(error);
            if (!c->parameters()->canWrite())
                return toolResult(socket, {{"ok", true}, {"changed", false}, {"message", "No parameter values changed"}});
            c->writeParameters();
        }
        return awaitCompletion(socket, tool);
    }

    if (tool == "connection_control") {
        if (action == "refresh_ports")
            c->refreshPorts();
        else if (action == "disconnect")
            c->disconnectDevice();
        else {
            const auto error = connectSource(c, args);
            if (!error.isEmpty())
                return fail(error);
        }
        return toolResult(socket, connectionStatus(c));
    }
    if (tool == "set_subscriptions") {
        if (c->ratesBusy())
            return fail("A subscription update is already in progress.");
        const auto error = applySubscriptions(c, args);
        if (!error.isEmpty())
            return fail(error);
        if (c->ratesBusy())
            return awaitCompletion(socket, tool);
        auto reply = ratesSummary(c->catalog());
        reply.insert("ok", true);
        reply.insert("timedOut", false);
        reply.insert("message", "Subscriptions already match target");
        return toolResult(socket, reply);
    }
    if (tool == "recording_control") {
        const auto state = c->recording().value("state").toString();
        if (action == "start") {
            if (state != "idle")
                return fail("Recording is not idle.");
            const int minutes = args.contains("maxMinutes") ? args.value("maxMinutes").toInt(-1) : c->recordMinutes();
            const int mib = args.contains("maxMiB") ? args.value("maxMiB").toInt(-1) : c->recordMiB();
            if (minutes < 0 || mib < 0)
                return fail("Recording limits must be non-negative integers.");
            c->startRecording(minutes, mib);
        } else {
            if (state != "recording")
                return fail("No active recording to stop.");
            c->stopRecording();
        }
        return toolResult(socket, QJsonObject::fromVariantMap(c->recording()));
    }
    if (tool == "replay_control") {
        if (action == "load") {
            const auto error = loadRecording(c, args.value("path").toString());
            if (!error.isEmpty())
                return fail(error);
        } else if (action == "close") {
            c->closeReplay();
        } else if (action == "play" || action == "pause") {
            c->play(action == "play");
        } else if (action == "seek") {
            const auto position = args.value("positionMs");
            if (!c->replay().value("ready").toBool() || !position.isDouble() || !std::isfinite(position.toDouble()))
                return fail("Seeking requires a ready replay and a finite positionMs.");
            c->seek(position.toDouble());
        } else if (action == "speed") {
            const auto factor = args.value("factor").toDouble();
            if (!std::isfinite(factor) || factor < 0.25 || factor > 4)
                return fail("Replay speed must be between 0.25 and 4.0.");
            c->speed(factor);
        }
        return toolResult(socket, QJsonObject::fromVariantMap(c->replay()));
    }
    if (tool == "diagnostics_control") {
        if (action == "echo") {
            const auto message = args.value("message").toString();
            if (message.toUtf8().size() > 478)
                return fail("Echo message exceeds 478 UTF-8 bytes.");
            c->echo(message);
        } else if (action == "reset_qos") {
            c->resetQos();
        } else if (action == "apply_preset") {
            const auto name = args.value("preset").toString();
            const auto presets = c->presets();
            if (std::none_of(presets.cbegin(), presets.cend(), [&](const QVariant &item) {
                    return item.toMap().value("name").toString() == name;
                }))
                return fail("Unknown preset: " + name);
            c->applyPreset(name);
        } else if (action == "set_view") {
            const int page = args.value("page").toInt(-1);
            const int seconds = args.value("seconds").toInt();
            if (args.contains("page") && (page < 0 || page > 4))
                return fail("page must be an integer from 0 to 4.");
            if (args.contains("seconds") && !ViewConfig::validSeconds(seconds))
                return fail("seconds must be 2, 5, 10, 20, 30 or 60.");
            if (args.contains("page"))
                c->setPage(page);
            if (args.contains("seconds"))
                c->setSeconds(seconds);
            if (args.contains("stacked"))
                c->setStacked(args.value("stacked").toBool());
        }
        return toolResult(socket, {{"ok", true}, {"action", action}, {"view", QJsonObject::fromVariantMap(c->view())}});
    }
    rpcError(socket, -32602, "Unknown tool");
}
