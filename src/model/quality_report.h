#pragma once

#include <QJsonObject>
#include <QString>

namespace recording {
QJsonObject analyzeRecording(const QString &dirOrCsvPath, double gapFactor = 3.0);
bool writeQualityReport(const QString &directory, QString *error = nullptr);
bool saveQualityReport(const QString &directory, const QJsonObject &report, QString *error = nullptr);
} // namespace recording
