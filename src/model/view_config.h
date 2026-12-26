#pragma once

#include <QColor>
#include <QList>
#include <QMap>
#include <QString>

struct TraceStyle {
    bool selected = false;
    int rate = 100;
    QColor color;
    bool automatic = true;
    double low = -1.0;
    double high = 1.0;
    bool visible = true;
};

using TraceStyles = QMap<QString, TraceStyle>;

struct ViewPreset {
    QString name;
    bool stacked = false;
    int seconds = 10;
    int catalogWidth = 460;
    bool catalogVisible = true;
    TraceStyles traces;
};

struct ViewConfig {
    bool mock = true;
    QString source = QStringLiteral("mock");
    QString port;
    int baud = 921600;
    int udpPort = 9870;
    bool mcpEnabled = false;
    int mcpPort = 19870;
    bool mcpAllowWrite = false;
    int width = 1440;
    int height = 900;
    bool maximized = false;
    int page = 0;
    int catalogWidth = 460;
    bool catalogVisible = true;
    bool stacked = false;
    int seconds = 10;
    bool useDeviceTime = false;
    double gapFactor = 3.0;
    QString recordDirectory;
    TraceStyles traces;

    static QString lastPath();
    static QString presetsPath();
    static QColor palette(int index);
    static bool validRange(double low, double high);
    static bool validSeconds(int seconds);
    static bool validGapFactor(double factor);
    static bool load(const QString &path, ViewConfig &config, QString &error);
    bool save(const QString &path, QString &error) const;
    static bool loadPresets(const QString &path, QList<ViewPreset> &presets, QString &error);
    static bool savePresets(const QString &path, const QList<ViewPreset> &presets, QString &error);
    static bool exportPreset(const QString &path, const ViewPreset &preset, const ViewConfig &base,
                             QString &error);
    static bool importPresets(const QString &path, QList<ViewPreset> &imported, QString &error);
};
