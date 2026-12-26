#include "view_config.h"

#include "protocol/messages.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <cmath>
#include <limits>
#include <utility>

QString ViewConfig::lastPath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
        .filePath(QStringLiteral("last_view.json"));
}

QString ViewConfig::presetsPath()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
        .filePath(QStringLiteral("presets.json"));
}

QColor ViewConfig::palette(int index)
{
    static const char *const colors[] = {
        "#40debf", "#67aaff", "#ffb35b", "#c99dff", "#ff788e", "#e1da68", "#67d5ff", "#a3e17c",
        "#ff99cb", "#6d8cff", "#f48e53", "#b7ccdc", "#80f1f6", "#ee83ff", "#c7f185", "#ffd3a0"
    };
    return QColor(QString::fromLatin1(colors[index % 16]));
}

bool ViewConfig::validRange(double low, double high)
{
    return std::isfinite(low) && std::isfinite(high) && high > low
        && std::abs(low) <= 1e40 && std::abs(high) <= 1e40 && high - low >= 1e-40;
}

bool ViewConfig::validSeconds(int n)
{
    return n == 2 || n == 5 || n == 10 || n == 20 || n == 30 || n == 60;
}

bool ViewConfig::validGapFactor(double factor)
{
    return factor == 0.0 || (std::isfinite(factor) && factor >= 1.0 && factor <= 100.0);
}

namespace {
const QString PresetsKind = QStringLiteral("skywalker-presets");

bool readJsonFile(const QString &path, QJsonObject &root, QString &error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    constexpr qint64 maxBytes = 32 * 1024 * 1024;
    const auto data = file.read(maxBytes + 1);
    if (data.size() > maxBytes) {
        error = QStringLiteral("视图文件过大");
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        error = QStringLiteral("JSON 解析失败 · 字节 %1 · %2").arg(parseError.offset).arg(parseError.errorString());
        return false;
    }
    root = document.object();
    return true;
}

bool tracesFromJson(const QJsonArray &array, TraceStyles &traces, QString &error)
{
    const double missing = std::numeric_limits<double>::quiet_NaN();
    for (const auto &value : array) {
        const auto object = value.toObject();
        const QString name = object.value("name").toString();
        TraceStyle item;
        item.selected = object.value("selected").toBool();
        item.rate = object.value("hz").toInt();
        item.automatic = object.value("auto").toBool(true);
        item.low = object.value("low").toDouble(missing);
        item.high = object.value("high").toDouble(missing);
        item.visible = object.value("visible").toBool(true);
        item.color = QColor(object.value("color").toString());
        if (name.isEmpty() || traces.contains(name) || name.toUtf8().size() > 255
            || !object.value("selected").isBool() || !sl::validRate(item.rate, sl::MaxRate)
            || !item.color.isValid() || item.color.alpha() != 255 || !ViewConfig::validRange(item.low, item.high)) {
            error = QStringLiteral("变量名重复或曲线配置无效 · %1").arg(name);
            return false;
        }
        traces.insert(name, item);
    }
    return true;
}

QJsonArray tracesToJson(const TraceStyles &traces)
{
    QJsonArray channels;
    for (auto it = traces.cbegin(); it != traces.cend(); ++it) {
        const auto &s = it.value();
        channels.append(QJsonObject{
            {"name", it.key()}, {"selected", s.selected}, {"hz", s.rate},
            {"color", s.color.name()}, {"auto", s.automatic}, {"low", s.low},
            {"high", s.high}, {"visible", s.visible}
        });
    }
    return channels;
}

QJsonObject viewToJson(const ViewConfig &view)
{
    const QJsonObject connection{{"mock", view.mock}, {"source", view.source},
                                 {"port", view.port}, {"baud", view.baud},
                                 {"udpPort", view.udpPort}};
    const QJsonObject layout{
        {"width", view.width}, {"height", view.height}, {"maximized", view.maximized}, {"page", view.page},
        {"catalogWidth", view.catalogWidth}, {"catalogVisible", view.catalogVisible},
        {"stacked", view.stacked}, {"seconds", view.seconds},
        {"use_device_time", view.useDeviceTime}, {"gap_factor", view.gapFactor}
    };
    const QJsonObject mcp{{"enabled", view.mcpEnabled}, {"port", view.mcpPort},
                          {"allowWrite", view.mcpAllowWrite}};
    return {{"version", 1}, {"connection", connection}, {"layout", layout}, {"mcp", mcp},
            {"recordDirectory", view.recordDirectory}, {"traces", tracesToJson(view.traces)}};
}

bool presetsFromJson(const QJsonObject &root, QList<ViewPreset> &presets, QString &error)
{
    if (root.value("version").toInt() != 1 || root.value("kind").toString() != PresetsKind
        || !root.value("presets").isArray()) {
        error = QStringLiteral("预设版本或结构不正确");
        return false;
    }
    QList<ViewPreset> next;
    const auto array = root.value("presets").toArray();
    for (const auto &value : array) {
        const auto object = value.toObject();
        ViewPreset preset;
        preset.name = object.value("name").toString().trimmed();
        preset.stacked = object.value("stacked").toBool();
        preset.seconds = object.value("seconds").toInt();
        preset.catalogWidth = object.value("catalogWidth").toInt();
        preset.catalogVisible = object.value("catalogVisible").toBool(true);
        if (preset.name.isEmpty() || preset.name.size() > 64 || !ViewConfig::validSeconds(preset.seconds)
            || preset.catalogWidth < 360 || preset.catalogWidth > 800 || !object.value("traces").isArray()
            || !object.value("stacked").isBool() || !object.value("catalogVisible").isBool()) {
            error = QStringLiteral("预设名称或布局无效 · ") + preset.name;
            return false;
        }
        if (!tracesFromJson(object.value("traces").toArray(), preset.traces, error))
            return false;
        next.append(std::move(preset));
    }
    presets = std::move(next);
    return true;
}

bool writeJsonFile(const QString &path, const QJsonObject &root, QString &error)
{
    const auto data = QJsonDocument(root).toJson(QJsonDocument::Indented);
#ifdef Q_OS_ANDROID
    // A document provider grants access to one file, not to sibling temporary files.
    if (path.startsWith(QStringLiteral("content://"))) {
        QFile document(path);
        if (!document.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || document.write(data) != data.size() || !document.flush()) {
            error = document.errorString();
            return false;
        }
        return true;
    }
#endif
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) {
        error = QStringLiteral("无法创建视图文件目录");
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(data) != data.size() || !file.commit()) {
        error = file.errorString();
        return false;
    }
    return true;
}
}

bool ViewConfig::load(const QString &path, ViewConfig &config, QString &error)
{
    QJsonObject root;
    if (!readJsonFile(path, root, error))
        return false;
    if (root.value("version").toInt() != 1 || !root.value("traces").isArray()
        || !root.value("connection").isObject() || !root.value("layout").isObject()) {
        error = QStringLiteral("视图版本或结构不正确");
        return false;
    }
    ViewConfig next;
    if (root.contains("mcp")) {
        const auto mcp = root.value("mcp").toObject();
        if (mcp.contains("port"))
            next.mcpPort = mcp.value("port").toInt(-1);
        if (!root.value("mcp").isObject()
            || (mcp.contains("enabled") && !mcp.value("enabled").isBool())
            || (mcp.contains("allowWrite") && !mcp.value("allowWrite").isBool())
            || next.mcpPort < 1024 || next.mcpPort > 65535) {
            error = QStringLiteral("MCP 设置无效");
            return false;
        }
        next.mcpEnabled = mcp.value("enabled").toBool();
        next.mcpAllowWrite = mcp.value("allowWrite").toBool();
    }
    const auto device = root.value("connection").toObject();
    next.mock = device.value("mock").toBool(true);
    next.source = device.contains("source")
        ? device.value("source").toString()
        : (next.mock ? QStringLiteral("mock") : QStringLiteral("serial"));
    next.port = device.value("port").toString();
    next.baud = device.value("baud").toInt();
    next.udpPort = device.contains("udpPort") ? device.value("udpPort").toInt(-1) : 9870;
    if (!device.value("mock").isBool() || !device.value("port").isString()
        || (next.source != QStringLiteral("mock") && next.source != QStringLiteral("serial")
            && next.source != QStringLiteral("udp"))
        || next.udpPort < 1024 || next.udpPort > 65535
        || next.port.size() > 512 || next.port.contains(QChar::Null)
        || (next.baud != 115200 && next.baud != 921600)) {
        error = QStringLiteral("连接设置无效");
        return false;
    }
    next.mock = next.source == QStringLiteral("mock");
    const auto layout = root.value("layout").toObject();
    next.width = layout.value("width").toInt();
    next.height = layout.value("height").toInt();
    next.maximized = layout.value("maximized").toBool();
    next.page = layout.value("page").toInt(-1);
    next.catalogWidth = layout.value("catalogWidth").toInt();
    next.catalogVisible = layout.value("catalogVisible").toBool(true);
    next.stacked = layout.value("stacked").toBool();
    next.seconds = layout.value("seconds").toInt();
    next.useDeviceTime = layout.value("use_device_time").toBool(next.useDeviceTime);
    if (layout.contains("gap_factor"))
        next.gapFactor = layout.value("gap_factor").toDouble(-1.0);
    if ((layout.contains("use_device_time") && !layout.value("use_device_time").isBool())
        || !validGapFactor(next.gapFactor)) {
        error = QStringLiteral("时间基准或断线倍数无效");
        return false;
    }
    if (next.width < 320 || next.width > 32768 || next.height < 320 || next.height > 32768
        || next.page < 0 || next.page > 5 || next.catalogWidth < 360 || next.catalogWidth > 800
        || !validSeconds(next.seconds)) {
        error = QStringLiteral("窗口大小、页面或时间范围无效");
        return false;
    }
    if (next.page == 5)
        next.page = 0;
    next.recordDirectory = root.value("recordDirectory").toString();
    if (!tracesFromJson(root.value("traces").toArray(), next.traces, error))
        return false;
    config = std::move(next);
    return true;
}

bool ViewConfig::save(const QString &path, QString &error) const
{
    return writeJsonFile(path, viewToJson(*this), error);
}

bool ViewConfig::loadPresets(const QString &path, QList<ViewPreset> &presets, QString &error)
{
    QJsonObject root;
    return readJsonFile(path, root, error) && presetsFromJson(root, presets, error);
}

bool ViewConfig::savePresets(const QString &path, const QList<ViewPreset> &presets, QString &error)
{
    QJsonArray array;
    for (const auto &preset : presets) {
        array.append(QJsonObject{
            {"name", preset.name}, {"stacked", preset.stacked}, {"seconds", preset.seconds},
            {"catalogWidth", preset.catalogWidth}, {"catalogVisible", preset.catalogVisible},
            {"traces", tracesToJson(preset.traces)}
        });
    }
    return writeJsonFile(path, {{"version", 1}, {"kind", PresetsKind}, {"presets", array}}, error);
}

bool ViewConfig::exportPreset(const QString &path, const ViewPreset &preset, const ViewConfig &base,
                              QString &error)
{
    ViewConfig view = base;
    view.stacked = preset.stacked;
    view.seconds = preset.seconds;
    view.catalogWidth = preset.catalogWidth;
    view.catalogVisible = preset.catalogVisible;
    view.traces = preset.traces;
    auto root = viewToJson(view);
    root.insert("name", preset.name);
    return writeJsonFile(path, root, error);
}

bool ViewConfig::importPresets(const QString &path, QList<ViewPreset> &imported, QString &error)
{
    QJsonObject root;
    if (!readJsonFile(path, root, error))
        return false;
    if (root.value("kind").toString() == PresetsKind && root.value("presets").isArray())
        return presetsFromJson(root, imported, error);

    ViewConfig view;
    if (!load(path, view, error))
        return false;
    auto name = root.value("name").toString().trimmed();
    if (name.isEmpty())
        name = QFileInfo(path).completeBaseName().trimmed();
    if (name.isEmpty())
        name = QStringLiteral("导入预设");
    imported = {ViewPreset{name.left(64), view.stacked, view.seconds, view.catalogWidth,
                           view.catalogVisible, view.traces}};
    return true;
}
