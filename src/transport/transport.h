#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

// All operations run on the transport's own event loop. A successful write
// means queued, not acknowledged. Replay adds typed signals for CSV samples.
class Transport : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~Transport() override = default;
    virtual bool open(QString &error) = 0;
    virtual void close() = 0;
    virtual bool write(const QByteArray &wire) = 0;

signals:
    void readyRead(const QByteArray &bytes);
    void failed(const QString &reason);
};
