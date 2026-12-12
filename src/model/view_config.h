#pragma once

#include <QColor>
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

struct ViewConfig {
    bool mock = true;
    QString port;
    int baud = 921600;
    int width = 1440;
    int height = 900;
    bool maximized = false;
    int page = 0;
    int catalogWidth = 460;
    bool catalogVisible = true;
    bool stacked = false;
    int seconds = 10;
    QString recordDirectory;
    TraceStyles traces;

    static QString lastPath();
    static QColor palette(int index);
    static bool validRange(double low, double high);
    static bool validSeconds(int seconds);
    static bool load(const QString &path, ViewConfig &config, QString &error);
    bool save(const QString &path, QString &error) const;
};
