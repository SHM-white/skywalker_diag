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

bool ViewConfig::load(const QString &path, ViewConfig &config, QString &error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.size() > 32 * 1024 * 1024) {
        error = QStringLiteral("视图文件过大");
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        error = QStringLiteral("JSON 解析失败 · 字节 %1 · %2").arg(parseError.offset).arg(parseError.errorString());
        return false;
    }
    const auto root = document.object();
    if (root.value("version").toInt() != 1 || !root.value("traces").isArray()
        || !root.value("connection").isObject() || !root.value("layout").isObject()) {
        error = QStringLiteral("视图版本或结构不正确");
        return false;
    }
    ViewConfig next;
    const auto device = root.value("connection").toObject();
    next.mock = device.value("mock").toBool(true);
    next.port = device.value("port").toString();
    next.baud = device.value("baud").toInt();
    if (!device.value("mock").isBool() || !device.value("port").isString()
        || next.port.size() > 512 || next.port.contains(QChar::Null)
        || (next.baud != 115200 && next.baud != 921600)) {
        error = QStringLiteral("连接设置无效");
        return false;
    }
    const auto layout = root.value("layout").toObject();
    next.width = layout.value("width").toInt();
    next.height = layout.value("height").toInt();
    next.maximized = layout.value("maximized").toBool();
    next.page = layout.value("page").toInt(-1);
    next.catalogWidth = layout.value("catalogWidth").toInt();
    next.catalogVisible = layout.value("catalogVisible").toBool(true);
    next.stacked = layout.value("stacked").toBool();
    next.seconds = layout.value("seconds").toInt();
    if (next.width < 320 || next.width > 32768 || next.height < 320 || next.height > 32768
        || next.page < 0 || next.page > 4 || next.catalogWidth < 360 || next.catalogWidth > 800
        || !validSeconds(next.seconds)) {
        error = QStringLiteral("窗口大小、页面或时间范围无效");
        return false;
    }
    next.recordDirectory = root.value("recordDirectory").toString();
    const auto traces = root.value("traces").toArray();
    const double missing = std::numeric_limits<double>::quiet_NaN();
    for (const auto &value : traces) {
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
        if (name.isEmpty() || next.traces.contains(name) || name.toUtf8().size() > 255
            || !object.value("selected").isBool() || !sl::validRate(item.rate, sl::MaxRate)
            || !item.color.isValid() || item.color.alpha() != 255 || !validRange(item.low, item.high)) {
            error = QStringLiteral("变量名重复或曲线配置无效 · %1").arg(name);
            return false;
        }
        next.traces.insert(name, item);
    }
    config = std::move(next);
    return true;
}

bool ViewConfig::save(const QString &path, QString &error) const
{
    const QJsonObject connection{{"mock", mock}, {"port", port}, {"baud", baud}};
    const QJsonObject layout{
        {"width", width}, {"height", height}, {"maximized", maximized}, {"page", page},
        {"catalogWidth", catalogWidth}, {"catalogVisible", catalogVisible},
        {"stacked", stacked}, {"seconds", seconds}
    };
    QJsonArray channels;
    for (auto it = traces.cbegin(); it != traces.cend(); ++it) {
        const auto &s = it.value();
        channels.append(QJsonObject{
            {"name", it.key()}, {"selected", s.selected}, {"hz", s.rate},
            {"color", s.color.name()}, {"auto", s.automatic}, {"low", s.low},
            {"high", s.high}, {"visible", s.visible}
        });
    }
    const QJsonObject root{{"version", 1}, {"connection", connection}, {"layout", layout},
                           {"recordDirectory", recordDirectory}, {"traces", channels}};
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
